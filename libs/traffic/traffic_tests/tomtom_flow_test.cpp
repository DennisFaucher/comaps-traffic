#include "testing/testing.hpp"

#include "traffic/speed_groups.hpp"
#include "traffic/traffic_info.hpp"
#include "traffic/traffic_matcher.hpp"
#include "traffic/tomtom_flow.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace std;

namespace traffic
{
namespace
{
vector<uint8_t> const kTestTile = {
    0x1a, 0x70, 0x78, 0x01, 0x0a, 0x0c, 0x74, 0x72, 0x61, 0x66, 0x66, 0x69, 0x63, 0x20, 0x66, 0x6c,
    0x6f, 0x77, 0x12, 0x15, 0x18, 0x02, 0x12, 0x06, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x22, 0x09,
    0x09, 0x80, 0x20, 0x80, 0x20, 0x0a, 0x80, 0x08, 0x00, 0x1a, 0x0d, 0x74, 0x72, 0x61, 0x66, 0x66,
    0x69, 0x63, 0x5f, 0x6c, 0x65, 0x76, 0x65, 0x6c, 0x1a, 0x15, 0x74, 0x72, 0x61, 0x66, 0x66, 0x69,
    0x63, 0x5f, 0x72, 0x6f, 0x61, 0x64, 0x5f, 0x63, 0x6f, 0x76, 0x65, 0x72, 0x61, 0x67, 0x65, 0x1a,
    0x0c, 0x72, 0x6f, 0x61, 0x64, 0x5f, 0x63, 0x6c, 0x6f, 0x73, 0x75, 0x72, 0x65, 0x22, 0x05, 0x15,
    0xcd, 0xcc, 0xcc, 0x3e, 0x22, 0x05, 0x15, 0x00, 0x00, 0x00, 0x00, 0x22, 0x02, 0x38, 0x01, 0x28,
    0x80, 0x20};

bool Near(double a, double b, double eps = 1e-6) { return fabs(a - b) <= eps; }
}  // namespace

UNIT_TEST(TomTomFlow_BuildFlowTileUrl)
{
  TEST_EQUAL(BuildFlowTileUrl({13, 2412, 3080}, "KEY123"),
             "https://api.tomtom.com/traffic/map/4/tile/flow/relative/13/2412/3080.pbf?key=KEY123", ());
}

UNIT_TEST(TomTomFlow_DecodeFlowTile)
{
  auto const segments = DecodeFlowTile(kTestTile, {13, 2412, 3080});
  TEST_EQUAL(segments.size(), size_t(1), ());
  if (segments.empty())
    return;
  auto const & seg = segments.front();
  TEST_EQUAL(seg.points.size(), size_t(2), ());
  if (!seg.points.empty())
  {
    TEST(Near(seg.points.front().lat, 40.69729900863674, 1e-9), ());
    TEST(Near(seg.points.front().lon, -73.98193359375, 1e-9), ());
  }
  if (seg.points.size() > 1)
  {
    TEST(Near(seg.points.back().lat, 40.69729900863674, 1e-9), ());
    TEST(Near(seg.points.back().lon, -73.9764404296875, 1e-9), ());
  }
  TEST(Near(seg.trafficLevel, 0.4, 1e-6), ());
  TEST(seg.roadClosure, ());
}

UNIT_TEST(TomTomFlow_DecodeFlowTileEmpty)
{
  TEST(DecodeFlowTile({}, {13, 0, 0}).empty(), ());
  TEST(DecodeFlowTile({0x1a, 0x02, 0x78, 0x01}, {13, 0, 0}).empty(), ());
}

UNIT_TEST(TomTomFlow_TilesForRect)
{
  auto const tiles = TilesForRect(40.69, -74.0, 40.71, -73.96, 13, 16);
  TEST(!tiles.empty(), ());
  TEST(tiles.size() <= 16u, ());
  for (auto const & tile : tiles)
  {
    TEST_EQUAL(tile.zoom, 13, ());
    TEST(tile.x >= 0 && tile.x < (1 << 13), ());
    TEST(tile.y >= 0 && tile.y < (1 << 13), ());
  }
  TEST(TilesForRect(40.69, -74.0, 40.71, -73.96, 13, 0).empty(), ());
}

UNIT_TEST(TomTomFlow_SpeedGroupFromTrafficLevel)
{
  TEST_EQUAL(SpeedGroupFromTrafficLevel(1.0, false), SpeedGroup::G5, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.9, false), SpeedGroup::G5, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.5, false), SpeedGroup::G3, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.4, false), SpeedGroup::G3, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.1, false), SpeedGroup::G1, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.05, false), SpeedGroup::G0, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(0.9, true), SpeedGroup::TempBlock, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(NAN, false), SpeedGroup::Unknown, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(1.5, false), SpeedGroup::G5, ());
  TEST_EQUAL(SpeedGroupFromTrafficLevel(-0.5, false), SpeedGroup::G0, ());
}

}  // namespace traffic
