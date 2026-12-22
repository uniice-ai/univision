univision_test(univision_inference_test detection detector_test.cc components_test.cc)

if(UNIVISION_WITH_ONNX)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(fixture "${CMAKE_CURRENT_BINARY_DIR}/mean.onnx")
  add_custom_command(OUTPUT "${fixture}"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/make_fixture.py" "${fixture}"
    DEPENDS make_fixture.py VERBATIM)
  target_sources(univision_inference_test PRIVATE "${fixture}" onnx_test.cc)
  target_compile_definitions(univision_inference_test PRIVATE UV_MEAN_MODEL="${fixture}")
endif()

if(UNIVISION_WITH_CUDA)
  find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc)
  target_sources(univision_inference_test PRIVATE cuda_image_test.cc)
  target_link_libraries(univision_inference_test PRIVATE ${OpenCV_LIBS})
endif()
