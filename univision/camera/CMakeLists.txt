univision_library(camera camera.cc linux/v4l2.cc)
target_link_libraries(univision_camera PUBLIC univision::core)
