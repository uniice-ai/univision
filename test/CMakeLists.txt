if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${UNIVISION_DEPLOY_DIR}/test")
endif()

if(UNIVISION_BUILD_TESTS)
  option(UNIVISION_TEST_REPLAY "Run model-backed detection and replay tests" OFF)
  univision_test(univision_log_test log common/log/log_test.cc common/log/macro_test.cc)
  if(NOT UNIVISION_LOG_ONLY)
    add_subdirectory(camera)
    add_subdirectory(image)
    add_subdirectory(inference)
    add_subdirectory(analytics)
    if(TARGET univision_pipeline)
      add_subdirectory(pipeline)
    endif()
    if(TARGET univision)
      add_subdirectory(cli)
      foreach(flag IN ITEMS -v --version)
        add_test(NAME univision${flag} COMMAND univision "${flag}")
        set_tests_properties(univision${flag} PROPERTIES
          PASS_REGULAR_EXPRESSION "version +: v[0-9]+[.][0-9]+[.][0-9]+.*commit_time +: .*commit +: .*md5 +: [0-9a-f]+"
          FAIL_REGULAR_EXPRESSION "UniVision started;fault_code="
          TIMEOUT 10)
      endforeach()
    endif()
    univision_test(univision_fault_test fault
      common/fault/fault_code_test.cc common/fault/fault_log_test.cc)
    univision_test(univision_config_test config common/config/config_test.cc)
    univision_test(univision_core_test core
      common/memory/core_test.cc common/concurrency/ring_buffer_test.cc)
  endif()
endif()

if(UNIVISION_BUILD_EXAMPLES)
  add_executable(univision_log_example examples/log_example.cc)
  if(UNIVISION_LOG_ONLY)
    target_link_libraries(univision_log_example PRIVATE univision::log)
  else()
    target_compile_definitions(univision_log_example PRIVATE UNIVISION_WITH_CONFIG)
    target_link_libraries(univision_log_example PRIVATE univision_app)
  endif()
endif()

if(UNIVISION_BUILD_BENCHMARKS)
  if(TARGET univision_pipeline)
    add_executable(vision_benchmark benchmark/vision_benchmark.cc)
    target_link_libraries(vision_benchmark PRIVATE univision::detection univision::pipeline)
  endif()
  add_executable(univision_log_benchmark benchmark/log_benchmark.cc)
  target_link_libraries(univision_log_benchmark PRIVATE
    univision::log benchmark::benchmark)
endif()

if(UNIVISION_BUILD_EXAMPLES AND TARGET univision_inference AND UNIVISION_WITH_TENSORRT)
  find_package(CUDAToolkit REQUIRED)
  find_library(ONNX_PARSER NAMES nvonnxparser libnvonnxparser.so.10)
  find_path(ONNX_PARSER_INCLUDE NvOnnxParser.h)
  if(ONNX_PARSER AND ONNX_PARSER_INCLUDE)
    add_executable(convert_model examples/convert_model.cc)
    target_compile_features(convert_model PRIVATE cxx_std_17)
    target_include_directories(convert_model SYSTEM PRIVATE
      ${TENSORRT_INCLUDE} ${ONNX_PARSER_INCLUDE})
    target_link_libraries(convert_model PRIVATE
      ${ONNX_PARSER} ${TENSORRT_LIBRARY} CUDA::cudart)
  endif()
endif()

# 直接核对 Linux 产物，防止新增调用把算法库或平台 SDK 带入下游。
if(UNIVISION_BUILD_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_READELF)
  foreach(module IN ITEMS tracking event visualization stream)
    if(TARGET univision_${module})
      add_test(NAME dependencies_${module} COMMAND "${CMAKE_COMMAND}"
        "-DREADELF=${CMAKE_READELF}" "-DMODULE=${module}"
        "-DLIBRARY=$<TARGET_FILE:univision_${module}>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/module_dependencies.cmake")
    endif()
  endforeach()
endif()

# 在测试 GPU 上生成模型，避免跨设备复用计划或在普通构建时初始化 CUDA。
if(TARGET tensor_model AND TARGET convert_model AND UNIVISION_TEST_REPLAY)
  set(pair_dir "${CMAKE_CURRENT_BINARY_DIR}/inference")
  add_test(NAME tensor_convert COMMAND convert_model
    "${pair_dir}/pair.onnx" "${pair_dir}/pair.engine")
  set_tests_properties(tensor_convert PROPERTIES FIXTURES_SETUP pair_engine TIMEOUT 90)
  add_test(NAME tensor_tensorrt COMMAND tensor_model tensorrt "${pair_dir}/pair.engine")
  set_tests_properties(tensor_tensorrt PROPERTIES FIXTURES_REQUIRED pair_engine TIMEOUT 30)
endif()
