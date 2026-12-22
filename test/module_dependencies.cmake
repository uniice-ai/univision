execute_process(COMMAND "${READELF}" -d "${LIBRARY}"
  OUTPUT_VARIABLE dynamic_section COMMAND_ERROR_IS_FATAL ANY)
# OpenCV 和图像处理的内部加速实现允许变化，输出模块不应直接引用算法。
set(forbidden "univision_(tracking|event|analytics|camera|replay|inference|detection|pipeline|stream|visualization)|nvinfer|onnxruntime|rknnrt|rclcpp")
if(MODULE STREQUAL "tracking" OR MODULE STREQUAL "event")
  string(APPEND forbidden "|opencv_|gst|univision_image")
elseif(MODULE STREQUAL "visualization")
  string(APPEND forbidden "|gst")
endif()
if(dynamic_section MATCHES "NEEDED[^\n]*lib(${forbidden})")
  message(FATAL_ERROR "${MODULE} 引入禁止的直接依赖 ${CMAKE_MATCH_0}")
endif()
