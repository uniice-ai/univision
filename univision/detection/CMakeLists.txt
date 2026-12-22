univision_library(detection detector.cc)
target_link_libraries(univision_detection PUBLIC univision::inference univision::image)
