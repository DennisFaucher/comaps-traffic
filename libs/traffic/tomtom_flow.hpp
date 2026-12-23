#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace traffic
{

struct LatLon
{
  double lat = 0.0;
  double lon = 0.0;
};

struct FlowSegment
{
  std::vector<LatLon> points;
  std::vector<size_t> lineStarts;
  double trafficLevel = 1.0;
  bool roadClosure = false;
  bool oneSide = false;
  bool leftHandTraffic = false;
};

struct TileKey
{
  int zoom = 0;
  int x = 0;
  int y = 0;

  bool operator==(TileKey const & o) const { return zoom == o.zoom && x == o.x && y == o.y; }
  bool operator<(TileKey const & o) const
  {
    if (zoom != o.zoom) return zoom < o.zoom;
    if (x != o.x) return x < o.x;
    return y < o.y;
  }
};

std::string BuildFlowTileUrl(TileKey const & key, std::string const & apiKey);

std::vector<FlowSegment> DecodeFlowTile(std::vector<uint8_t> const & tile, TileKey const & key);

std::vector<TileKey> TilesForRect(double minLat, double minLon, double maxLat, double maxLon, int zoom,
                                  int maxTiles);

}  // namespace traffic
