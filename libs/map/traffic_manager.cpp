#include "map/traffic_manager.hpp"

#include "drape_frontend/drape_engine.hpp"
#include "drape_frontend/traffic_generator.hpp"
#include "drape_frontend/visual_params.hpp"

#include "geometry/mercator.hpp"

#include "platform/http_client.hpp"
#include "platform/platform.hpp"
#include "platform/secure_storage.hpp"

#include "traffic/speed_groups.hpp"
#include "traffic/tomtom_flow.hpp"
#include "traffic/traffic_matcher.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"

#include <algorithm>
#include <map>
#include <memory>

using namespace std::chrono;

namespace
{
/** Poll interval for traffic data */
auto constexpr kUpdateInterval = minutes(1);

auto constexpr kOutdatedDataTimeout = minutes(5) + kUpdateInterval;
auto constexpr kNetworkErrorTimeout = minutes(20);

auto constexpr kMaxRetriesCount = 5;

int constexpr kMinFlowTileZoom = 13;
int constexpr kMaxFlowTileZoom = 16;
int constexpr kMaxFlowTilesPerPoll = 16;

// A flow tile fetched within this time is reused instead of being requested again (each request is billed).
auto constexpr kTileCacheTtl = kUpdateInterval;
size_t constexpr kMaxCachedTiles = 64;

// Pause after a viewport-triggered wakeup so that a continuous pan coalesces into a single poll.
auto constexpr kViewportSettleTime = std::chrono::milliseconds(300);

std::string const kTomTomApiKeySecureStorageKey = "TomTomTrafficApiKey";

std::string LoadTomTomApiKey()
{
  std::string key;
  if (GetPlatform().GetSecureStorage().Load(kTomTomApiKeySecureStorageKey, key) && !key.empty())
    return key;
  return {};
}

std::vector<traffic::TileKey> FlowTilesForScreen(ScreenBase const & screen)
{
  double const zoom = df::GetZoomLevel(screen.GetScale());
  if (zoom < df::kRoadClass0ZoomLevel)
    return {};

  m2::RectD const rect = screen.ClipRect();
  ms::LatLon const topLeft = mercator::ToLatLon(m2::PointD(rect.minX(), rect.maxY()));
  ms::LatLon const bottomRight = mercator::ToLatLon(m2::PointD(rect.maxX(), rect.minY()));
  int const flowTileZoom =
      static_cast<int>(std::clamp(zoom, static_cast<double>(kMinFlowTileZoom), static_cast<double>(kMaxFlowTileZoom)));
  return traffic::TilesForRect(bottomRight.m_lat, topLeft.m_lon, topLeft.m_lat, bottomRight.m_lon, flowTileZoom,
                               kMaxFlowTilesPerPoll);
}

bool IsUsableKey(std::string const & key)
{
  return !key.empty() && key != "YOUR_API_KEY" && key != "YOUR_TOMTOM_API_KEY";
}
}  // namespace

bool TrafficManager::HasApiKey() const
{
  return IsUsableKey(LoadTomTomApiKey());
}

void TrafficManager::SetApiKey(std::string const & apiKey)
{
  GetPlatform().GetSecureStorage().Save(kTomTomApiKeySecureStorageKey, apiKey);
  if (IsEnabled())
    SchedulePoll();
}

void TrafficManager::ClearApiKey()
{
  GetPlatform().GetSecureStorage().Remove(kTomTomApiKeySecureStorageKey);
}

TrafficManager::TrafficManager(GetMwmsByRectFn const & getMwmsByRectFn, size_t maxCacheSizeBytes,
                               traffic::TrafficObserver & observer)
  : m_getMwmsByRectFn(getMwmsByRectFn)
  , m_currentDataVersion(0)
  , m_observer(&observer)
  , m_state(TrafficState::Disabled)
  , m_isRunning(true)
  , m_isPaused(false)
  , m_thread(&TrafficManager::ThreadRoutine, this)
{
  CHECK(m_getMwmsByRectFn != nullptr, ());
}

TrafficManager::~TrafficManager()
{
#ifdef DEBUG
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    ASSERT(!m_isRunning, ());
  }
#endif
}

void TrafficManager::Teardown()
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_isRunning)
      return;
    m_isRunning = false;
  }
  m_condition.notify_one();
  m_thread.join();
}

TrafficManager::TrafficState TrafficManager::GetState() const
{
  return m_state;
}

void TrafficManager::SetStateListener(TrafficStateChangedFn const & onStateChangedFn)
{
  m_onStateChangedFn = onStateChangedFn;
}

void TrafficManager::SetEnabled(bool enabled)
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (enabled == IsEnabled())
      return;
    Clear();
    ChangeState(enabled ? TrafficState::Enabled : TrafficState::Disabled);
  }

  m_drapeEngine.SafeCall(&df::DrapeEngine::EnableTraffic, enabled);

  if (enabled)
    SchedulePoll();
  else if (m_observer != nullptr)
  {
    // OnTrafficInfoClear expects the GUI thread (see RoutingSession).
    GetPlatform().RunTask(Platform::Thread::Gui, [this]()
    {
      if (m_observer != nullptr)
        m_observer->OnTrafficInfoClear();
    });
  }
}

void TrafficManager::Clear()
{
  m_activeDrapeMwms.clear();
  m_activeRoutingMwms.clear();
  m_lastDrapeMwmsByRect.clear();
  m_lastRoutingMwmsByRect.clear();
  m_pendingPoll = false;
  m_polledTiles.clear();
  m_tileCache.clear();
  m_lastPollTime = std::chrono::steady_clock::time_point{};
}

void TrafficManager::SetDrapeEngine(ref_ptr<df::DrapeEngine> engine)
{
  m_drapeEngine.Set(engine);
}

void TrafficManager::SetDataSource(DataSource const & dataSource)
{
  m_dataSource = &dataSource;
}

void TrafficManager::SetCurrentDataVersion(int64_t dataVersion)
{
  m_currentDataVersion = dataVersion;
}

void TrafficManager::OnMwmDeregistered(platform::LocalCountryFile const & countryFile)
{
  // TODO we don’t need this any more (called by Framework::OnMapDeregistered())
}

void TrafficManager::OnDestroySurface()
{
  Pause();
}

void TrafficManager::OnRecoverSurface()
{
  Resume();
}

void TrafficManager::UpdateActiveMwms(m2::RectD const & rect, std::vector<MwmSet::MwmId> & lastMwmsByRect,
                                      std::set<MwmSet::MwmId> & activeMwms)
{
  auto mwms = m_getMwmsByRectFn(rect);
  if (lastMwmsByRect == mwms)
    return;
  lastMwmsByRect = mwms;

  {
    std::lock_guard<std::mutex> lock(m_mutex);
    activeMwms.clear();
    for (auto const & mwm : mwms)
      if (mwm.IsAlive())
        activeMwms.insert(mwm);
  }
  if (!IsInvalidState())
    SchedulePoll();
}

void TrafficManager::UpdateMyPosition(MyPosition const & myPosition)
{
  // Side of square around |myPosition|. Every mwm which is covered by the square
  // will get traffic info.
  double constexpr kSquareSideM = 5000.0;
  m_currentPosition = {myPosition, true /* initialized */};

  if (!IsEnabled() || IsInvalidState() || m_isPaused)
    return;

  m2::RectD const rect = mercator::RectByCenterXYAndSizeInMeters(myPosition.m_position, kSquareSideM / 2.0);
  // Request traffic.
  UpdateActiveMwms(rect, m_lastRoutingMwmsByRect, m_activeRoutingMwms);
}

void TrafficManager::UpdateViewport(ScreenBase const & screen)
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_currentModelView = {screen, true /* initialized */};
  }

  if (!IsEnabled() || IsInvalidState() || m_isPaused)
    return;

  if (df::GetZoomLevel(screen.GetScale()) < df::kRoadClass0ZoomLevel)
    return;

  // Request traffic.
  UpdateActiveMwms(screen.ClipRect(), m_lastDrapeMwmsByRect, m_activeDrapeMwms);

  // The MWM set rarely changes while panning, so also poll when the viewport reaches a flow tile
  // that the last poll did not cover.
  bool needsPoll = false;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto const & tile : FlowTilesForScreen(screen))
    {
      if (m_polledTiles.count(tile) == 0)
      {
        needsPoll = true;
        break;
      }
    }
  }
  if (needsPoll)
    SchedulePoll();
}

void TrafficManager::SchedulePoll()
{
  if (!IsEnabled() || m_isPaused)
    return;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pendingPoll = true;
  }
  m_condition.notify_one();
}

void TrafficManager::ThreadRoutine()
{
  while (true)
  {
    {
      std::unique_lock<std::mutex> lock(m_mutex);
      m_condition.wait_for(lock, kUpdateInterval, [this]
      {
        return !m_isRunning || (m_pendingPoll && !m_isPaused);
      });
      if (!m_isRunning)
        return;
      if (m_isPaused)
        continue;
      if (m_pendingPoll)
      {
        // Let a pan or zoom gesture settle; PollOnce reads the latest viewport.
        m_condition.wait_for(lock, kViewportSettleTime, [this] { return !m_isRunning; });
        if (!m_isRunning)
          return;
      }
      m_pendingPoll = false;
    }
    if (!IsEnabled())
      continue;
    PollOnce();
  }
}

void TrafficManager::PollOnce()
{
  std::string const apiKey = LoadTomTomApiKey();
  if (!IsUsableKey(apiKey))
  {
    LOG(LWARNING, ("Traffic: no TomTom API key configured, skipping poll"));
    ChangeState(TrafficState::NoData);
    return;
  }
  if (m_dataSource == nullptr)
    return;

  std::pair<ScreenBase, bool> modelView;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    modelView = m_currentModelView;
  }
  if (!modelView.second)
    return;
  if (df::GetZoomLevel(modelView.first.GetScale()) < df::kRoadClass0ZoomLevel)
    return;

  auto const tiles = FlowTilesForScreen(modelView.first);
  if (tiles.empty())
    return;

  {
    // Optimistically mark the tiles as covered so viewport updates during the poll do not queue a redundant one.
    std::lock_guard<std::mutex> lock(m_mutex);
    m_polledTiles = std::set<traffic::TileKey>(tiles.begin(), tiles.end());
  }

  ChangeState(TrafficState::WaitingData);

  std::map<MwmSet::MwmId, traffic::TrafficInfo::Coloring> merged;
  bool anyOk = false;
  size_t fetchedTileCount = 0;
  size_t decodedSegmentCount = 0;
  size_t cachedTileCount = 0;
  auto const mergeTile = [&merged](std::map<MwmSet::MwmId, traffic::TrafficInfo::Coloring> const & tileColoring)
  {
    for (auto const & [mwmId, coloring] : tileColoring)
      merged[mwmId].insert(coloring.begin(), coloring.end());
  };
  for (auto const & tileKey : tiles)
  {
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      auto const it = m_tileCache.find(tileKey);
      if (it != m_tileCache.end() && steady_clock::now() - it->second.m_fetchedAt < kTileCacheTtl)
      {
        mergeTile(it->second.m_coloring);
        ++cachedTileCount;
        anyOk = true;
        continue;
      }
    }

    std::string url = traffic::BuildFlowTileUrl(tileKey, apiKey);
    platform::HttpClient request(url);
    request.SetTimeout(15.0);
    std::string response;
    if (!request.RunHttpRequest(response) || request.ErrorCode() != 200)
    {
      LOG(LWARNING, ("Traffic: TomTom tile request failed, status =", request.ErrorCode()));
      {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_polledTiles.erase(tileKey);
      }
      continue;
    }
    anyOk = true;
    ++fetchedTileCount;
    std::vector<uint8_t> tile(response.begin(), response.end());
    auto const segments = traffic::DecodeFlowTile(tile, tileKey);
    decodedSegmentCount += segments.size();
    std::map<MwmSet::MwmId, traffic::TrafficInfo::Coloring> tileColoring;
    for (auto const & segment : segments)
      traffic::MatchFlowSegmentToFeatures(*m_dataSource, segment, tileColoring);
    mergeTile(tileColoring);
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      m_tileCache[tileKey] = {steady_clock::now(), std::move(tileColoring)};
    }
  }

  {
    // Drop expired tiles and bound the cache size.
    std::lock_guard<std::mutex> lock(m_mutex);
    auto const now = steady_clock::now();
    for (auto it = m_tileCache.begin(); it != m_tileCache.end();)
      it = (now - it->second.m_fetchedAt > kOutdatedDataTimeout) ? m_tileCache.erase(it) : std::next(it);
    while (m_tileCache.size() > kMaxCachedTiles)
    {
      auto oldest = m_tileCache.begin();
      for (auto it = m_tileCache.begin(); it != m_tileCache.end(); ++it)
        if (it->second.m_fetchedAt < oldest->second.m_fetchedAt)
          oldest = it;
      m_tileCache.erase(oldest);
    }
  }

  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lastPollTime = steady_clock::now();
  }

  if (!anyOk)
  {
    ChangeState(TrafficState::NetworkError);
    return;
  }
  size_t matchedSegmentCount = 0;
  for (auto const & [mwmId, coloring] : merged)
    matchedSegmentCount += coloring.size();
  LOG(LINFO, ("Traffic: TomTom poll fetched", fetchedTileCount, "+", cachedTileCount, "cached /", tiles.size(),
              "tiles; decoded",
              decodedSegmentCount, "flow segments; matched", matchedSegmentCount, "road segments across",
              merged.size(), "MWMs"));
  if (merged.empty())
  {
    ChangeState(TrafficState::NoData);
    return;
  }

  std::vector<traffic::TrafficInfo> infos;
  infos.reserve(merged.size());
  for (auto const & kv : merged)
  {
    if (!kv.first.IsAlive() || kv.second.empty())
      continue;
    traffic::TrafficInfo info(kv.first, m_currentDataVersion.load());
    info.SetColoring(kv.second);
    m_drapeEngine.SafeCall(&df::DrapeEngine::UpdateTraffic, static_cast<traffic::TrafficInfo const &>(info));
    infos.emplace_back(std::move(info));
  }
  // Send the whole poll to the routing observer so it can rebuild once after all MWMs are updated.
  if (m_observer != nullptr && !infos.empty())
    m_observer->OnTrafficInfoAdded(std::move(infos));
  ChangeState(TrafficState::Enabled);
}

bool TrafficManager::IsEnabled() const
{
  return m_state != TrafficState::Disabled;
}

bool TrafficManager::IsInvalidState() const
{
  return m_state == TrafficState::NetworkError;
}

void TrafficManager::ChangeState(TrafficState newState)
{
  if (m_state == newState)
    return;

  m_state = newState;

  GetPlatform().RunTask(Platform::Thread::Gui, [this, newState]()
  {
    if (m_onStateChangedFn != nullptr)
      m_onStateChangedFn(newState);
  });
}

void TrafficManager::OnEnterForeground()
{
  Resume();
}

void TrafficManager::OnEnterBackground()
{
  Pause();
}

void TrafficManager::Pause()
{
  m_isPaused = true;
}

void TrafficManager::Resume()
{
  if (!m_isPaused)
    return;

  m_isPaused = false;
  SchedulePoll();
}

void TrafficManager::SetSimplifiedColorScheme(bool simplified)
{
  m_hasSimplifiedColorScheme = simplified;
  m_drapeEngine.SafeCall(&df::DrapeEngine::SetSimplifiedTrafficColors, simplified);
}

std::string DebugPrint(TrafficManager::TrafficState state)
{
  switch (state)
  {
  case TrafficManager::TrafficState::Disabled: return "Disabled";
  case TrafficManager::TrafficState::Enabled: return "Enabled";
  case TrafficManager::TrafficState::WaitingData: return "WaitingData";
  case TrafficManager::TrafficState::Outdated: return "Outdated";
  case TrafficManager::TrafficState::NoData: return "NoData";
  case TrafficManager::TrafficState::NetworkError: return "NetworkError";
  case TrafficManager::TrafficState::ExpiredData: return "ExpiredData";
  case TrafficManager::TrafficState::ExpiredApp: return "ExpiredApp";
  default: ASSERT(false, ("Unknown state"));
  }
  return "Unknown";
}
