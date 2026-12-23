#include "traffic/tomtom_flow.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace traffic
{
namespace
{
constexpr double kTileResolution = 256.0;
constexpr double kPi = 3.14159265358979323846;

uint32_t ReadVarint(std::vector<uint8_t> const & buf, size_t & pos)
{
  uint64_t result = 0;
  unsigned shift = 0;
  while (pos < buf.size())
  {
    uint8_t const byte = buf[pos++];
    result |= static_cast<uint64_t>(byte & 0x7F) << shift;
    if ((byte & 0x80) == 0)
      return static_cast<uint32_t>(result);
    shift += 7;
    if (shift >= 32)
      break;
  }
  return 0;
}

void SkipField(std::vector<uint8_t> const & buf, size_t & pos, uint32_t wireType)
{
  switch (wireType)
  {
  case 0:
    ReadVarint(buf, pos);
    break;
  case 1:
    pos = std::min(pos + 8, buf.size());
    break;
  case 2: {
    uint32_t const len = ReadVarint(buf, pos);
    pos = std::min(pos + len, buf.size());
    break;
  }
  case 5:
    pos = std::min(pos + 4, buf.size());
    break;
  default:
    pos = buf.size();
    break;
  }
}

uint32_t ReadPackedVarints(std::vector<uint8_t> const & buf, size_t & pos, std::vector<uint32_t> & out)
{
  uint32_t const len = ReadVarint(buf, pos);
  size_t const end = std::min(pos + len, buf.size());
  while (pos < end)
    out.push_back(ReadVarint(buf, pos));
  return len;
}

struct DecodedValue
{
  double number = 0.0;
  std::string string;
  bool boolean = false;
};

int32_t ZigZagDecode(uint32_t value)
{
  return static_cast<int32_t>((value >> 1) ^ -static_cast<int32_t>(value & 1));
}

void DecodeValue(std::vector<uint8_t> const & buf, size_t & pos, DecodedValue & value)
{
  while (pos < buf.size())
  {
    uint32_t const tag = ReadVarint(buf, pos);
    if (tag == 0)
      break;
    uint32_t const field = tag >> 3;
    uint32_t const wireType = tag & 7;
    switch (field)
    {
    case 1:
      if (wireType == 2)
      {
        uint32_t const len = ReadVarint(buf, pos);
        size_t const end = std::min(pos + len, buf.size());
        value.string.assign(buf.begin() + pos, buf.begin() + end);
        pos = end;
      }
      else
        SkipField(buf, pos, wireType);
      break;
    case 2:
      if (wireType == 5 && pos + 4 <= buf.size())
      {
        float v = 0.0f;
        std::memcpy(&v, buf.data() + pos, 4);
        pos += 4;
        value.number = static_cast<double>(v);
      }
      else
        SkipField(buf, pos, wireType);
      break;
    case 3:
      if (wireType == 1 && pos + 8 <= buf.size())
      {
        double v = 0.0;
        std::memcpy(&v, buf.data() + pos, 8);
        pos += 8;
        value.number = v;
      }
      else
        SkipField(buf, pos, wireType);
      break;
    case 7:
      if (wireType == 0)
        value.boolean = ReadVarint(buf, pos) != 0;
      else
        SkipField(buf, pos, wireType);
      break;
    default:
      SkipField(buf, pos, wireType);
      break;
    }
  }
}

void DecodeGeometry(std::vector<uint32_t> const & encoded, uint32_t extent, TileKey const & key,
                    std::vector<LatLon> & points, std::vector<size_t> & lineStarts)
{
  int32_t x = 0, y = 0;
  size_t i = 0;
  while (i < encoded.size())
  {
    uint32_t const commandAndCount = encoded[i++];
    uint32_t const command = commandAndCount & 0x7;
    uint32_t const count = commandAndCount >> 3;
    if (command == 1 || command == 2)
    {
      for (uint32_t n = 0; n < count && i + 1 < encoded.size(); ++n)
      {
        if (command == 1)
          lineStarts.push_back(points.size());
        x += ZigZagDecode(encoded[i++]);
        y += ZigZagDecode(encoded[i++]);
        double const worldX = (static_cast<double>(key.x) * extent + x) / (extent * static_cast<double>(1u << key.zoom));
        double const worldY = (static_cast<double>(key.y) * extent + y) / (extent * static_cast<double>(1u << key.zoom));
        double const lon = worldX * 360.0 - 180.0;
        double const lat = std::atan(std::sinh(kPi * (1.0 - 2.0 * worldY))) * 180.0 / kPi;
        points.push_back({lat, lon});
      }
    }
    else if (command != 7)
    {
      break;
    }
  }
}

void DecodeLayer(std::vector<uint8_t> const & layerBuf, TileKey const & key, std::vector<FlowSegment> & out)
{
  std::vector<std::string> keys;
  std::vector<DecodedValue> values;
  std::vector<std::vector<uint8_t>> featureBufs;
  uint32_t extent = 4096;
  bool hasTrafficLayer = false;

  size_t pos = 0;
  while (pos < layerBuf.size())
  {
    uint32_t const tag = ReadVarint(layerBuf, pos);
    if (tag == 0)
      break;
    uint32_t const field = tag >> 3;
    uint32_t const wireType = tag & 7;
    if (field == 1 && wireType == 2)
    {
      uint32_t const len = ReadVarint(layerBuf, pos);
      std::string name(layerBuf.begin() + pos, layerBuf.begin() + std::min(pos + len, layerBuf.size()));
      pos += len;
      hasTrafficLayer = name == "Traffic flow" || name == "traffic flow";
    }
    else if (field == 2 && wireType == 2)
    {
      uint32_t const len = ReadVarint(layerBuf, pos);
      size_t const end = std::min(pos + len, layerBuf.size());
      featureBufs.emplace_back(layerBuf.begin() + pos, layerBuf.begin() + end);
      pos = end;
    }
    else if (field == 3 && wireType == 2)
    {
      uint32_t const len = ReadVarint(layerBuf, pos);
      keys.emplace_back(layerBuf.begin() + pos, layerBuf.begin() + std::min(pos + len, layerBuf.size()));
      pos += len;
    }
    else if (field == 4 && wireType == 2)
    {
      uint32_t const len = ReadVarint(layerBuf, pos);
      std::vector<uint8_t> valueBuf(layerBuf.begin() + pos, layerBuf.begin() + std::min(pos + len, layerBuf.size()));
      pos += len;
      DecodedValue value;
      size_t valuePos = 0;
      DecodeValue(valueBuf, valuePos, value);
      values.push_back(std::move(value));
    }
    else if (field == 5 && wireType == 0)
    {
      extent = ReadVarint(layerBuf, pos);
    }
    else
    {
      SkipField(layerBuf, pos, wireType);
    }
  }

  if (!hasTrafficLayer)
    return;

  for (auto const & featureBuf : featureBufs)
  {
    size_t p = 0;
    std::vector<uint32_t> tags;
    std::vector<uint32_t> geometry;
    uint32_t type = 0;
    while (p < featureBuf.size())
    {
      uint32_t const tag = ReadVarint(featureBuf, p);
      if (tag == 0)
        break;
      uint32_t const field = tag >> 3;
      uint32_t const wireType = tag & 7;
      if (field == 2 && wireType == 2)
        ReadPackedVarints(featureBuf, p, tags);
      else if (field == 3 && wireType == 0)
        type = ReadVarint(featureBuf, p);
      else if (field == 4 && wireType == 2)
        ReadPackedVarints(featureBuf, p, geometry);
      else
        SkipField(featureBuf, p, wireType);
    }

    if (type != 2 || geometry.empty())
      continue;

    FlowSegment segment;
    for (size_t i = 0; i + 1 < tags.size(); i += 2)
    {
      uint32_t const keyIdx = tags[i];
      uint32_t const valueIdx = tags[i + 1];
      if (keyIdx >= keys.size() || valueIdx >= values.size())
        continue;
      std::string const & name = keys[keyIdx];
      DecodedValue const & value = values[valueIdx];
      if (name == "traffic_level")
        segment.trafficLevel = value.number;
      else if (name == "road_closure")
        segment.roadClosure = value.boolean;
      else if (name == "traffic_road_coverage")
        segment.oneSide = value.string == "one_side";
      else if (name == "left_hand_traffic")
        segment.leftHandTraffic = value.boolean;
    }
    DecodeGeometry(geometry, extent, key, segment.points, segment.lineStarts);
    if (!segment.points.empty())
      out.push_back(std::move(segment));
  }
}

int TileCoordinate(double value, int zoom)
{
  double const n = static_cast<double>(1u << zoom);
  int coord = static_cast<int>(std::floor(value * n));
  return std::clamp(coord, 0, static_cast<int>(n) - 1);
}

double MercatorY(double latDeg)
{
  double const phi = latDeg * kPi / 180.0;
  return (1.0 - std::log(std::tan(phi) + 1.0 / std::cos(phi)) / kPi) / 2.0;
}
}  // namespace

std::string BuildFlowTileUrl(TileKey const & key, std::string const & apiKey)
{
  return "https://api.tomtom.com/traffic/map/4/tile/flow/relative/" + std::to_string(key.zoom) + "/" +
         std::to_string(key.x) + "/" + std::to_string(key.y) + ".pbf?key=" + apiKey;
}

std::vector<FlowSegment> DecodeFlowTile(std::vector<uint8_t> const & tile, TileKey const & key)
{
  std::vector<FlowSegment> out;
  size_t pos = 0;
  while (pos < tile.size())
  {
    uint32_t const tag = ReadVarint(tile, pos);
    if (tag == 0)
      break;
    uint32_t const field = tag >> 3;
    uint32_t const wireType = tag & 7;
    if (field == 3 && wireType == 2)
    {
      uint32_t const len = ReadVarint(tile, pos);
      std::vector<uint8_t> layerBuf(tile.begin() + pos, tile.begin() + std::min(pos + len, tile.size()));
      pos += len;
      DecodeLayer(layerBuf, key, out);
    }
    else
    {
      SkipField(tile, pos, wireType);
    }
  }
  return out;
}

std::vector<TileKey> TilesForRect(double minLat, double minLon, double maxLat, double maxLon, int zoom,
                                  int maxTiles)
{
  std::vector<TileKey> result;
  if (zoom < 0 || zoom > 22 || maxTiles <= 0)
    return result;
  int const x0 = TileCoordinate((minLon + 180.0) / 360.0, zoom);
  int const x1 = TileCoordinate((maxLon + 180.0) / 360.0, zoom);
  int const y0 = TileCoordinate(MercatorY(maxLat), zoom);
  int const y1 = TileCoordinate(MercatorY(minLat), zoom);
  for (int y = y0; y <= y1 && static_cast<int>(result.size()) < maxTiles; ++y)
    for (int x = x0; x <= x1 && static_cast<int>(result.size()) < maxTiles; ++x)
      result.push_back({zoom, x, y});
  return result;
}

}  // namespace traffic
