function(univision_test name component)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE
    univision::${component} GTest::gtest_main Threads::Threads)
  set(workdir "${PROJECT_SOURCE_DIR}/univsion_test/${name}")
  file(MAKE_DIRECTORY "${workdir}")
  add_test(NAME ${name} COMMAND ${name} WORKING_DIRECTORY "${workdir}")
  set_tests_properties(${name} PROPERTIES TIMEOUT 60)
endfunction()
