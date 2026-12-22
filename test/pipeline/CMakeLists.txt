univision_test(univision_pipeline_test pipeline
  camera_options_test.cc render_test.cc timing_test.cc event_output_test.cc)
univision_test(univision_stream_options_test stream stream_options_test.cc)
target_link_libraries(univision_pipeline_test PRIVATE yaml-cpp)

option(UNIVISION_TEST_STREAM "Run external RTSP restart test" OFF)
if(UNIVISION_TEST_STREAM)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(STREAM_PROBE REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil)
  univision_test(univision_stream_test stream stream_test.cc)
  target_link_libraries(univision_stream_test PRIVATE PkgConfig::STREAM_PROBE)
  set_tests_properties(univision_stream_test PROPERTIES TIMEOUT 120)
endif()

# 模型和 SDK 独立下载，普通单元测试无需访问网络或 GPU。
option(UNIVISION_TEST_REPLAY "Run model-backed two-channel replay" OFF)
if(UNIVISION_TEST_REPLAY AND TARGET univision)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  foreach(backend IN ITEMS onnx tensorrt)
    string(TOUPPER "${backend}" feature)
    if(UNIVISION_WITH_${feature})
      set(workdir "${PROJECT_SOURCE_DIR}/univsion_test/replay_${backend}")
      file(MAKE_DIRECTORY "${workdir}")
      add_test(NAME replay_${backend}
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/replay.py"
          $<TARGET_FILE:univision> "${PROJECT_SOURCE_DIR}" "${backend}" "${UNIVISION_WITH_CUDA}")
      set_tests_properties(replay_${backend} PROPERTIES TIMEOUT 100
        WORKING_DIRECTORY "${workdir}")
    endif()
  endforeach()
endif()
