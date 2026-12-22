find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs videoio)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.20)

univision_library(visualization visualization/options.cc visualization/render.cc)
target_link_libraries(univision_visualization
  PUBLIC univision::tracking_types opencv_core yaml-cpp
  PRIVATE univision::image opencv_imgproc)

univision_library(stream stream/options.cc stream/gstreamer.cc)
target_link_libraries(univision_stream
  PUBLIC opencv_core yaml-cpp
  PRIVATE univision::log Threads::Threads PkgConfig::GST)

# 旧版 GStreamer 的 NVENC 预设与新显卡不兼容时可用 FFmpeg 编码。
pkg_check_modules(NVENC QUIET IMPORTED_TARGET libavcodec libavutil libswscale)
if(NVENC_FOUND)
  target_link_libraries(univision_stream PRIVATE PkgConfig::NVENC)
  target_compile_definitions(univision_stream PRIVATE UV_FFMPEG_NVENC)
endif()

univision_library(pipeline pipeline.cc diagnostics/capture.cc diagnostics/window.cc
  event/outbox.cc event/jsonl.cc)
target_link_libraries(univision_pipeline
  PUBLIC univision::analytics univision::visualization univision::stream ${OpenCV_LIBS}
  PRIVATE univision::camera univision::replay univision::detection yaml-cpp)
