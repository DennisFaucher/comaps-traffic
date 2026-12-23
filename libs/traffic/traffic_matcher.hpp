#pragma once

#include "traffic/speed_groups.hpp"
#include "traffic/traffic_info.hpp"
#include "traffic/tomtom_flow.hpp"

#include "geometry/point2d.hpp"
#include "geometry/rect2d.hpp"

#include <map>
#include <vector>

class DataSource;

namespace traffic
{

SpeedGroup SpeedGroupFromTrafficLevel(double trafficLevel, bool roadClosure);

void MatchFlowSegmentToFeatures(DataSource const & dataSource, FlowSegment const & segment, m2::RectD const & rect,
                                std::map<MwmSet::MwmId, TrafficInfo::Coloring> & out);

}  // namespace traffic
