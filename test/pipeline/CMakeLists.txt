univision_test(univision_pipeline_test pipeline
  camera_options_test.cc render_test.cc timing_test.cc event_output_test.cc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(STREAM_GST REQUIRED IMPORTED_TARGET gstreamer-1.0)
univision_test(univision_stream_options_test stream stream_options_test.cc session_status_test.cc)
target_link_libraries(univision_stream_options_test PRIVATE PkgConfig::STREAM_GST)
target_link_libraries(univision_pipeline_test PRIVATE yaml-cpp)

option(UNIVISION_TEST_STREAM "Run external RTSP restart test" OFF)
if(UNIVISION_TEST_STREAM)
  find_package(OpenCV 4 REQUIRED COMPONENTS videoio)
  pkg_check_modules(STREAM_PROBE REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil)
  univision_test(univision_stream_test stream stream_test.cc)
  target_link_libraries(univision_stream_test PRIVATE opencv_videoio PkgConfig::STREAM_PROBE)
  # 直接运行 CTest 缺少外部重启协调器时，明确标为跳过。
  set_tests_properties(univision_stream_test PROPERTIES TIMEOUT 240
    SKIP_REGULAR_EXPRESSION "requires a disposable MediaMTX server")
endif()

# 模型和 SDK 独立下载，普通单元测试无需访问网络或 GPU。
option(UNIVISION_TEST_REPLAY "Run model-backed two-channel replay" OFF)
option(UNIVISION_TEST_FOUR_STREAMS "Include four 1080p channels in model replay tests" OFF)
if(UNIVISION_TEST_FOUR_STREAMS AND NOT UNIVISION_TEST_REPLAY)
  message(FATAL_ERROR "Four-stream tests require UNIVISION_TEST_REPLAY=ON")
endif()
if(UNIVISION_TEST_REPLAY AND TARGET univision)
  find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs)
  add_executable(make_replay_frame make_replay_frame.cc)
  target_link_libraries(make_replay_frame PRIVATE opencv_core opencv_imgcodecs opencv_imgproc)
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
      if(UNIVISION_TEST_FOUR_STREAMS)
        add_test(NAME four_streams_${backend}
          COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/resource_replay.py"
            "${backend}" --four-streams --frames 16 --timeout 90
            --binary $<TARGET_FILE:univision> --generator $<TARGET_FILE:make_replay_frame>)
        set_tests_properties(four_streams_${backend} PROPERTIES TIMEOUT 120
          RUN_SERIAL TRUE WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
      endif()
    endif()
  endforeach()
endif()
