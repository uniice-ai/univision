# 共享帧与轨迹值类型，使用者无需链接任何算法实现。
add_library(univision_tracking_types INTERFACE)
add_library(univision::tracking_types ALIAS univision_tracking_types)
target_link_libraries(univision_tracking_types INTERFACE univision::detection_types)

univision_library(tracking tracking/byte_tracker.cc)
target_link_libraries(univision_tracking PUBLIC univision::tracking_types)

univision_library(event event/rules.cc)
target_link_libraries(univision_event PUBLIC univision::tracking_types PRIVATE yaml-cpp)

# 保留原有的串行跟踪和规则组合接口。
univision_library(analytics engine.cc)
target_link_libraries(univision_analytics PUBLIC univision::tracking univision::event)
