cmake_minimum_required(VERSION 3.22)
project(UniVision LANGUAGES CXX)

option(UNIVISION_LOG_ONLY "Build logging without fault, config or memory modules" OFF)
option(UNIVISION_BUILD_EXAMPLES "Build example programs" ${PROJECT_IS_TOP_LEVEL})
option(UNIVISION_BUILD_TESTS "Build GoogleTest suites" OFF)
option(UNIVISION_BUILD_BENCHMARKS "Build performance benchmarks" OFF)

if(PROJECT_IS_TOP_LEVEL)
  if(PROJECT_BINARY_DIR STREQUAL PROJECT_SOURCE_DIR)
    message(FATAL_ERROR "Use an out-of-source build under build/")
  endif()
  set(UNIVISION_DEPLOY_DIR "${PROJECT_SOURCE_DIR}/deploy/univision")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${UNIVISION_DEPLOY_DIR}/bin")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${UNIVISION_DEPLOY_DIR}/lib")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}")
  set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
  if(NOT UNIVISION_LOG_ONLY)
    configure_file(config/camera.yaml
      "${UNIVISION_DEPLOY_DIR}/config/camera.yaml" COPYONLY)
    configure_file(config/replay.yaml
      "${UNIVISION_DEPLOY_DIR}/config/replay.yaml" COPYONLY)
    configure_file(config/univision.yaml
      "${UNIVISION_DEPLOY_DIR}/config/univision.yaml" COPYONLY)
  endif()
endif()

include(scripts/cmake/CompilerOptions.cmake)
include(scripts/cmake/Dependencies.cmake)
if(UNIVISION_BUILD_TESTS)
  enable_testing()
  include(scripts/cmake/Testing.cmake)
endif()

add_subdirectory(univision)
if(UNIVISION_BUILD_TESTS OR UNIVISION_BUILD_EXAMPLES OR UNIVISION_BUILD_BENCHMARKS)
  add_subdirectory(test)
endif()
