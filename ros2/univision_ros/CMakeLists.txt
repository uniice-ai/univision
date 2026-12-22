cmake_minimum_required(VERSION 3.22)
project(univision_ros)
find_package(ament_cmake REQUIRED)
set(deps rclcpp rclcpp_components camera_info_manager sensor_msgs
    diagnostic_msgs univision_msgs vision_msgs std_msgs)
foreach(dep IN LISTS deps)
  find_package(${dep} REQUIRED)
endforeach()
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs)
set(UNIVISION_WITH_OPENCV ON CACHE BOOL "Build the rendering pipeline")
add_subdirectory(../.. vision)

add_library(nodes SHARED src/nodes.cc)
# 切换源码快照后旧对象可能仍引用过期 ABI，链接时报告，避免首帧才崩溃。
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_options(nodes PRIVATE "LINKER:--no-undefined")
endif()
ament_target_dependencies(nodes ${deps})
target_link_libraries(nodes univision::pipeline univision::camera
  univision::analytics univision::inference ${OpenCV_LIBS})
foreach(node IN ITEMS Camera Detection Tracking Event Visualization Stream Diagnostics)
  string(TOLOWER "${node}" name)
  rclcpp_components_register_node(nodes
    PLUGIN "uniice::vision::ros::${node}Node"
    EXECUTABLE "${name}_node")
endforeach()
install(TARGETS nodes univision_pipeline univision_camera univision_analytics
  univision_inference univision_core univision_fault univision_config univision_log
  LIBRARY DESTINATION lib)
install(DIRECTORY launch DESTINATION share/${PROJECT_NAME})
option(BUILD_TESTING "Build ROS 2 frame synchronization tests" ON)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  enable_testing()
  add_executable(frame_sync_test ../../test/ros2/frame_sync_test.cc)
  target_include_directories(frame_sync_test PRIVATE src)
  ament_target_dependencies(frame_sync_test univision_msgs)
  target_link_libraries(frame_sync_test univision::core GTest::gtest_main ${OpenCV_LIBS})
  add_test(NAME frame_sync_test COMMAND frame_sync_test)
endif()
ament_package()
