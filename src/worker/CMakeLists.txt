# Module worker: vòng worker theo contract (run.cpp). Contract là public, phần cài đặt private.
add_library(ktmbot_worker STATIC run.cpp)
target_include_directories(ktmbot_worker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_worker PUBLIC ktmbot_lib_gametypes)
find_package(Threads REQUIRED)
target_link_libraries(ktmbot_worker PRIVATE Threads::Threads)   # luồng ghi của latency.hpp
target_compile_features(ktmbot_worker PUBLIC cxx_std_20)

if(BUILD_TESTING)
  add_executable(ktmbot-worker-run-test tests/run_test.cpp)
  target_link_libraries(ktmbot-worker-run-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_run COMMAND ktmbot-worker-run-test)
  set_tests_properties(module_worker_run PROPERTIES TIMEOUT 60)
  add_executable(ktmbot-worker-latency-log-test tests/latency_log_test.cpp)
  target_link_libraries(ktmbot-worker-latency-log-test PRIVATE ktmbot_worker Threads::Threads)
  add_test(NAME module_worker_latency_log COMMAND ktmbot-worker-latency-log-test)
  set_tests_properties(module_worker_latency_log PROPERTIES TIMEOUT 60)
  # Tiêu chí xong của contract nhật ký từng bot; PR cài đặt đã bỏ cờ KTMBOT_JOURNAL_CRITERIA, chạy ở mọi lần build.
  add_executable(ktmbot-worker-journal-criteria-test tests/journal_criteria_test.cpp)
  target_link_libraries(ktmbot-worker-journal-criteria-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_journal_criteria COMMAND ktmbot-worker-journal-criteria-test)
  set_tests_properties(module_worker_journal_criteria PROPERTIES TIMEOUT 90)
  # Tiêu chí xong của contract luôn ở trong game.
  add_executable(ktmbot-worker-in-game-criteria-test tests/in_game_criteria_test.cpp)
  target_link_libraries(ktmbot-worker-in-game-criteria-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_in_game_criteria COMMAND ktmbot-worker-in-game-criteria-test)
  set_tests_properties(module_worker_in_game_criteria PROPERTIES TIMEOUT 60)
  # Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294).
  add_executable(ktmbot-worker-control-criteria-test tests/control_criteria_test.cpp)
  target_link_libraries(ktmbot-worker-control-criteria-test PRIVATE ktmbot_worker)
  add_test(NAME module_worker_control_criteria COMMAND ktmbot-worker-control-criteria-test)
  set_tests_properties(module_worker_control_criteria PROPERTIES TIMEOUT 90)
endif()
