find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs videoio)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.20)
univision_library(pipeline
  pipeline.cc
  diagnostics/window.cc
  visualization/options.cc
  visualization/render.cc
  stream/options.cc
  stream/gstreamer.cc)
target_link_libraries(univision_pipeline
  PUBLIC univision::analytics ${OpenCV_LIBS}
  PRIVATE univision::camera univision::replay univision::detection yaml-cpp PkgConfig::GST)

# 旧版 GStreamer 的 NVENC 预设与新显卡不兼容时可用 FFmpeg 编码。
pkg_check_modules(NVENC QUIET IMPORTED_TARGET libavcodec libavutil libswscale)
if(NVENC_FOUND)
  target_link_libraries(univision_pipeline PRIVATE PkgConfig::NVENC)
  target_compile_definitions(univision_pipeline PRIVATE UV_FFMPEG_NVENC)
endif()
