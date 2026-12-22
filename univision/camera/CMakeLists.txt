univision_library(camera camera.cc linux/v4l2.cc)
target_link_libraries(univision_camera PUBLIC univision::core)

# 本地解码与 V4L2 分离，单独使用相机库时无需链接视频解码器。
if(UNIVISION_WITH_OPENCV)
  find_package(OpenCV 4 REQUIRED COMPONENTS core imgcodecs videoio)
  univision_library(replay replay.cc)
  target_link_libraries(univision_replay PUBLIC univision::core PRIVATE ${OpenCV_LIBS})
endif()
