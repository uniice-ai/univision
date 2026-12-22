cmake_minimum_required(VERSION 3.22)
project(univision_bringup)
find_package(ament_cmake REQUIRED)

# 独立入口只选择节点，不复制参数定义和平台默认值。
foreach(node IN ITEMS camera detection tracking event visualization stream diagnostics)
  configure_file(node.launch.py.in ${node}.launch.py @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${node}.launch.py
          DESTINATION share/${PROJECT_NAME}/launch)
endforeach()
install(FILES ../univision_ros/launch/pipeline.launch.py
        DESTINATION share/${PROJECT_NAME}/launch)
ament_package()
