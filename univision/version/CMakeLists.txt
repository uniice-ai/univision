# 源码快照可由打包流程提前生成，构建过程无需 Git 仓库。
set(PRODUCT_COMMIT_TIME "unknown")
set(PRODUCT_COMMIT_ID "unknown")
set(snapshot "${CMAKE_CURRENT_SOURCE_DIR}/version_info.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${snapshot}")
include("${snapshot}" OPTIONAL)
if(NOT PRODUCT_COMMIT_TIME OR NOT PRODUCT_COMMIT_ID)
  set(PRODUCT_COMMIT_TIME "unknown")
  set(PRODUCT_COMMIT_ID "unknown")
endif()

configure_file(version_config.h.in version_config.h @ONLY)
add_library(univision_version STATIC version.cc)
add_library(univision::version ALIAS univision_version)
target_compile_features(univision_version PUBLIC cxx_std_17)
target_include_directories(univision_version
  PUBLIC "${PROJECT_SOURCE_DIR}"
  PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
