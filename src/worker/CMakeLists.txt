# Module worker: vòng worker theo contract (run.cpp). Contract là public, phần cài đặt private.
# Đường cũ (daemon.cpp, run_daemon) vẫn build trong target ktmbot-worker ở CMakeLists.txt gốc tới khi ghép.
add_library(ktmbot_worker STATIC run.cpp)
target_include_directories(ktmbot_worker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_worker PUBLIC ktmbot_lib_gametypes)
target_compile_features(ktmbot_worker PUBLIC cxx_std_20)

if(BUILD_TESTING)
  add_executable(ktmbot-worker-run-test tests/run_test.cpp)
  target_link_libraries(ktmbot-worker-run-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_run COMMAND ktmbot-worker-run-test)
  set_tests_properties(module_worker_run PROPERTIES TIMEOUT 60)
endif()
