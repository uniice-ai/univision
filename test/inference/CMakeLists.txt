univision_test(univision_inference_test inference detector_test.cc)

if(UNIVISION_WITH_ONNX)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(fixture "${CMAKE_CURRENT_BINARY_DIR}/mean.onnx")
  add_custom_command(OUTPUT "${fixture}"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/make_fixture.py" "${fixture}"
    DEPENDS make_fixture.py VERBATIM)
  target_sources(univision_inference_test PRIVATE "${fixture}" onnx_test.cc)
  target_compile_definitions(univision_inference_test PRIVATE UV_MEAN_MODEL="${fixture}")
endif()
