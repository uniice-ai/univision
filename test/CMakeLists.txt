if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${UNIVISION_DEPLOY_DIR}/test")
endif()

if(UNIVISION_BUILD_TESTS)
  univision_test(univision_log_test log common/log/log_test.cc common/log/macro_test.cc)
  if(NOT UNIVISION_LOG_ONLY)
    add_subdirectory(camera)
    add_subdirectory(inference)
    add_subdirectory(analytics)
    if(TARGET univision)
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
  add_executable(univision_log_benchmark benchmark/log_benchmark.cc)
  target_link_libraries(univision_log_benchmark PRIVATE
    univision::log benchmark::benchmark_main)
endif()
