# Module worker: vòng worker theo contract (run.cpp). Contract là public, phần cài đặt private.
add_library(ktmbot_worker STATIC run.cpp)
target_include_directories(ktmbot_worker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_worker PUBLIC ktmbot_lib_gametypes)
target_compile_features(ktmbot_worker PUBLIC cxx_std_20)

if(BUILD_TESTING)
  add_executable(ktmbot-worker-run-test tests/run_test.cpp)
  target_link_libraries(ktmbot-worker-run-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_run COMMAND ktmbot-worker-run-test)
  set_tests_properties(module_worker_run PROPERTIES TIMEOUT 60)
  # Tiêu chí xong của contract bản config đang chạy (cờ khai báo ở libs/gametypes/CMakeLists.txt): cùng run_test.cpp
  # thêm ca behavior_running_reported. PR cài đặt bỏ điều kiện và định nghĩa này cho ktmbot-worker-run-test.
  if(KTMBOT_RUNNING_CONFIG_CRITERIA)
    add_executable(ktmbot-worker-running-criteria-test tests/run_test.cpp)
    target_link_libraries(ktmbot-worker-running-criteria-test PRIVATE ktmbot_worker)
    target_compile_definitions(ktmbot-worker-running-criteria-test PRIVATE KTMBOT_RUNNING_CONFIG_CRITERIA=1)
    add_test(NAME module_worker_running_criteria COMMAND ktmbot-worker-running-criteria-test)
    set_tests_properties(module_worker_running_criteria PROPERTIES TIMEOUT 60)
  endif()
endif()
