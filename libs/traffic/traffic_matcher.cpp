#include "traffic/traffic_matcher.hpp"

#include "traffic/speed_groups.hpp"

#include "indexer/data_source.hpp"
#include "indexer/feature.hpp"
#include "indexer/feature_data.hpp"
#include "indexer/feature_decl.hpp"
#include "indexer/scales.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"
#include "geometry/rect2d.hpp"

#include "routing_common/car_model.hpp"

#include "base/assert.hpp"
#include "base/math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace traffic
{
namespace
{
double constexpr kMaxMatchDistanceMeters = 25.0;
double constexpr kMetersPerDegree = 111320.0;

double PointToSegmentDistance(double px, double py, double ax, double ay, double bx, double by)
{
  double const dx = bx - ax;
  double const dy = by - ay;
  double const len2 = dx * dx + dy * dy;
  double t = len2 > 0.0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0;
  t = std::clamp(t, 0.0, 1.0);
  double const cx = ax + t * dx;
  double const cy = ay + t * dy;
  return std::hypot(px - cx, py - cy);
}

struct DirectionalDistances
{
  double forward = std::numeric_limits<double>::max();
  double reverse = std::numeric_limits<double>::max();
};

DirectionalDistances GetDirectionalDistances(FlowSegment const & flow, m2::PointD const & roadFrom,
                                             m2::PointD const & roadTo)
{
  DirectionalDistances result;
  if (flow.points.size() < 2)
    return result;

  ms::LatLon const fromLatLon = mercator::ToLatLon(roadFrom);
  ms::LatLon const toLatLon = mercator::ToLatLon(roadTo);
  size_t const lineCount = flow.lineStarts.empty() ? 1 : flow.lineStarts.size();
  for (size_t lineIdx = 0; lineIdx < lineCount; ++lineIdx)
  {
    size_t const start = flow.lineStarts.empty() ? 0 : flow.lineStarts[lineIdx];
    size_t const end = flow.lineStarts.empty() || lineIdx + 1 == lineCount ? flow.points.size()
                                                                          : flow.lineStarts[lineIdx + 1];
    for (size_t i = start; i + 1 < end; ++i)
    {
      LatLon const & flowFrom = flow.points[i];
      LatLon const & flowTo = flow.points[i + 1];
      double const scaleX = kMetersPerDegree *
                            std::cos((flowFrom.lat + flowTo.lat + fromLatLon.m_lat + toLatLon.m_lat) *
                                     (math::pi / 720.0));
      double const flowFromX = flowFrom.lon * scaleX;
      double const flowFromY = flowFrom.lat * kMetersPerDegree;
      double const flowToX = flowTo.lon * scaleX;
      double const flowToY = flowTo.lat * kMetersPerDegree;
      double const roadFromX = fromLatLon.m_lon * scaleX;
      double const roadFromY = fromLatLon.m_lat * kMetersPerDegree;
      double const roadToX = toLatLon.m_lon * scaleX;
      double const roadToY = toLatLon.m_lat * kMetersPerDegree;

      double const distance = (PointToSegmentDistance(flowFromX, flowFromY, roadFromX, roadFromY, roadToX, roadToY) +
                               PointToSegmentDistance(flowToX, flowToY, roadFromX, roadFromY, roadToX, roadToY)) /
                              2.0;
      double const dot = (flowToX - flowFromX) * (roadToX - roadFromX) +
                         (flowToY - flowFromY) * (roadToY - roadFromY);
      if (dot > 0.0)
        result.forward = std::min(result.forward, distance);
      else if (dot < 0.0)
        result.reverse = std::min(result.reverse, distance);
    }
  }
  return result;
}

void AddColoring(std::map<MwmSet::MwmId, TrafficInfo::Coloring> & out, MwmSet::MwmId const & mwmId,
                 TrafficInfo::RoadSegmentId const & segmentId, SpeedGroup group)
{
  auto & coloring = out[mwmId];
  auto const [it, inserted] = coloring.emplace(segmentId, group);
  if (!inserted)
    it->second = MergeSpeedGroups(it->second, group);
}
}  // namespace

SpeedGroup SpeedGroupFromTrafficLevel(double trafficLevel, bool roadClosure)
{
  if (roadClosure)
    return SpeedGroup::TempBlock;
  if (!std::isfinite(trafficLevel))
    return SpeedGroup::Unknown;
  return GetSpeedGroupByPercentage(std::clamp(trafficLevel, 0.0, 1.0) * 100.0);
}

void MatchFlowSegmentToFeatures(DataSource const & dataSource, FlowSegment const & segment,
                                std::map<MwmSet::MwmId, TrafficInfo::Coloring> & out)
{
  if (segment.points.empty())
    return;

  // Only roads near the flow segment can match, so search a small box around it instead of the whole viewport.
  m2::RectD rect;
  for (auto const & p : segment.points)
    rect.Add(mercator::FromLatLon(p.lat, p.lon));
  double const margin = mercator::MetersToMercator(2.0 * kMaxMatchDistanceMeters);
  rect.Inflate(margin, margin);

  SpeedGroup const group = SpeedGroupFromTrafficLevel(segment.trafficLevel, segment.roadClosure);
  if (group == SpeedGroup::Unknown)
    return;

  auto const & model = routing::CarModel::AllLimitsInstance();
  int const scale = scales::GetUpperScale();

  dataSource.ForEachInRect(
      [&model, &segment, group, &out](FeatureType & ft)
      {
        if (ft.GetGeomType() != feature::GeomType::Line)
          return;
        feature::TypesHolder const types(ft);
        if (!model.IsRoad(types))
          return;
        auto const & points = ft.GetPoints(FeatureType::BEST_GEOMETRY);
        if (points.size() < 2)
          return;

        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
          DirectionalDistances const distances = GetDirectionalDistances(segment, points[i], points[i + 1]);
          uint32_t const fid = ft.GetID().m_index;
          uint16_t const idx = static_cast<uint16_t>(i);
          MwmSet::MwmId const & mwmId = ft.GetID().m_mwmId;
          if (model.IsOneWay(types))
          {
            if (std::min(distances.forward, distances.reverse) <= kMaxMatchDistanceMeters)
              AddColoring(out, mwmId,
                          TrafficInfo::RoadSegmentId(fid, idx, TrafficInfo::RoadSegmentId::kForwardDirection), group);
          }
          else if (!segment.oneSide)
          {
            if (std::min(distances.forward, distances.reverse) > kMaxMatchDistanceMeters)
              continue;
            AddColoring(out, mwmId,
                        TrafficInfo::RoadSegmentId(fid, idx, TrafficInfo::RoadSegmentId::kForwardDirection), group);
            AddColoring(out, mwmId,
                        TrafficInfo::RoadSegmentId(fid, idx, TrafficInfo::RoadSegmentId::kReverseDirection), group);
          }
          else
          {
            if (distances.forward <= kMaxMatchDistanceMeters)
              AddColoring(out, mwmId,
                          TrafficInfo::RoadSegmentId(fid, idx, TrafficInfo::RoadSegmentId::kForwardDirection), group);
            if (distances.reverse <= kMaxMatchDistanceMeters)
              AddColoring(out, mwmId,
                          TrafficInfo::RoadSegmentId(fid, idx, TrafficInfo::RoadSegmentId::kReverseDirection), group);
          }
        }
      },
      rect, scale);
}

}  // namespace traffic
