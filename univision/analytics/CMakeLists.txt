univision_library(analytics tracker.cc events.cc)
target_link_libraries(univision_analytics PUBLIC univision::core PRIVATE yaml-cpp)
