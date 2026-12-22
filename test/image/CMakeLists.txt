if(UNIVISION_WITH_OPENCV OR UNIVISION_WITH_CUDA OR UNIVISION_WITH_RGA)
  univision_test(univision_image_test image processor_test.cc yuv_test.cc)
endif()

if(UNIVISION_WITH_CUDA)
  target_sources(univision_image_test PRIVATE cuda_test.cc)
endif()
