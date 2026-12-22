set(workdir "${PROJECT_SOURCE_DIR}/univsion_test/univision_cli")
file(MAKE_DIRECTORY "${workdir}")
add_test(NAME univision_cli
  COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:univision>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cli.cmake"
  WORKING_DIRECTORY "${workdir}")
set_tests_properties(univision_cli PROPERTIES TIMEOUT 30)
