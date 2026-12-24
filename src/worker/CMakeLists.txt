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
  # Tiêu chí xong của contract luôn ở trong game (cờ khai báo ở CMakeLists.txt gốc); PR cài đặt bỏ điều kiện.
  if(KTMBOT_IN_GAME_CRITERIA)
    add_executable(ktmbot-worker-in-game-criteria-test tests/in_game_criteria_test.cpp)
    target_link_libraries(ktmbot-worker-in-game-criteria-test PRIVATE ktmbot_worker)
    add_test(NAME module_worker_in_game_criteria COMMAND ktmbot-worker-in-game-criteria-test)
    set_tests_properties(module_worker_in_game_criteria PROPERTIES TIMEOUT 60)
  endif()
endif()
