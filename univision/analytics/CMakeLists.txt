univision_library(analytics tracking/byte_tracker.cc event/rules.cc)
target_link_libraries(univision_analytics PUBLIC univision::core PRIVATE yaml-cpp)
