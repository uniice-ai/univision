if(UNIVISION_BUILD_TESTS)
  univision_test(univision_camera_test camera camera_test.cc capture_stats_test.cc sequence_test.cc)
  # 实体设备必须显式指定，默认 CTest 不打开任何摄像头。
  add_executable(camera_modes modes.cc)
  add_executable(camera_soak soak.cc)
  target_link_libraries(camera_soak PRIVATE univision::camera Threads::Threads)
endif()

if(TARGET univision_replay)
  find_package(OpenCV 4 REQUIRED COMPONENTS core imgcodecs videoio)
  univision_test(univision_replay_test replay replay_test.cc)
  target_link_libraries(univision_replay_test PRIVATE ${OpenCV_LIBS})
endif()
