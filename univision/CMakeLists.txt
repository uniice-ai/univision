univision_library(log common/log/logger.cc common/log/rotating_sink.cc)
target_link_libraries(univision_log
  PUBLIC fmt::fmt
  PRIVATE spdlog::spdlog Threads::Threads)

if(UNIVISION_LOG_ONLY)
  return()
endif()

univision_library(fault common/fault/fault_codes.cc common/fault/fault_log.cc)
target_link_libraries(univision_fault PUBLIC univision::log)
univision_library(config common/config/config.cc)
target_link_libraries(univision_config PUBLIC univision::log PRIVATE yaml-cpp)
univision_library(core common/memory/buffer_pool.cc)
target_link_libraries(univision_core PUBLIC
  univision::config univision::fault Threads::Threads)

add_subdirectory(camera)
add_subdirectory(image)
add_subdirectory(inference)
add_subdirectory(detection)
add_subdirectory(analytics)
if(UNIVISION_WITH_OPENCV)
  add_subdirectory(pipeline)
endif()

if(PROJECT_IS_TOP_LEVEL OR UNIVISION_BUILD_EXAMPLES)
  add_library(univision_app OBJECT univision.cc)
  target_link_libraries(univision_app PUBLIC univision::core yaml-cpp)
  if(TARGET univision_pipeline)
    target_link_libraries(univision_app PUBLIC univision::pipeline)
    target_compile_definitions(univision_app PRIVATE UV_PIPELINE)
  endif()
endif()

if(PROJECT_IS_TOP_LEVEL)
  add_subdirectory(version)
  add_executable(univision main.cc)
  target_link_libraries(univision PRIVATE univision_app univision::version)
  # 兼容原案的可执行文件名。使用同目录相对链接，复制到运行镜像后仍然有效。
  add_custom_command(TARGET univision POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E create_symlink
            "$<TARGET_FILE_NAME:univision>" "$<TARGET_FILE_DIR:univision>/univision_app"
    BYPRODUCTS "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/univision_app"
    VERBATIM)
endif()
