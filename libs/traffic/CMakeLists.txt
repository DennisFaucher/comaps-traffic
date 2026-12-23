project(traffic)

set(SRC
  speed_groups.cpp
  speed_groups.hpp
  traffic_cache.cpp
  traffic_cache.hpp
  traffic_info.cpp
  traffic_info.hpp
  tomtom_flow.cpp
  tomtom_flow.hpp
  traffic_matcher.cpp
  traffic_matcher.hpp
)

omim_add_library(${PROJECT_NAME} ${SRC})

target_link_libraries(${PROJECT_NAME}
  PUBLIC
    indexer
  PRIVATE
    base
    coding
    platform
    routing_common
)

omim_add_test_subdirectory(traffic_tests)
