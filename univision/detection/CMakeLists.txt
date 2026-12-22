add_library(univision_detection_types INTERFACE)
add_library(univision::detection_types ALIAS univision_detection_types)
target_compile_features(univision_detection_types INTERFACE cxx_std_17)
target_include_directories(univision_detection_types INTERFACE
  "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>")

univision_library(detection detector.cc decoder.cc)
target_link_libraries(univision_detection PUBLIC univision::detection_types univision::inference univision::image)
