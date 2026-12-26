# Module manager: admin HTTP API. Contract là public, phần cài đặt private.
# Không link persistence: manager chỉ thấy contracts::Store và contracts::BehaviorFiles.
add_library(ktmbot_manager STATIC server.cpp behavior_api.cpp migrate.cpp json.cpp)
target_include_directories(ktmbot_manager PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_compile_features(ktmbot_manager PUBLIC cxx_std_20)
target_link_libraries(ktmbot_manager PRIVATE Threads::Threads OpenSSL::Crypto)

if(BUILD_TESTING)
  add_test(NAME manager_http COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/manager_http_test.py"
           "$<TARGET_FILE:ktmbot-manager>" "${CMAKE_SOURCE_DIR}/config")
  if(KTMBOT_KILL_TIME_CRITERIA)   # overrides_drop (KiemTheMobile#298); PR cài đặt bỏ cờ
    set_tests_properties(manager_http PROPERTIES ENVIRONMENT "KTMBOT_KILL_TIME_CRITERIA=1")
  endif()
  # Tiêu chí xong của contract bản config đang chạy (chạy ở mọi lần build).
  add_executable(ktmbot-manager-running-criteria-test tests/running_criteria_test.cpp)
  target_link_libraries(ktmbot-manager-running-criteria-test PRIVATE ktmbot_manager ktmbot_lib_gametypes)
  add_test(NAME module_manager_running_criteria COMMAND ktmbot-manager-running-criteria-test)
endif()
# Tiêu chí xong của contract thao tác treo (KiemTheMobile#250). PR cài đặt đã bỏ cờ
# KTMBOT_RECONCILE_CRITERIA, chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-manager-release-criteria-test tests/release_criteria_test.cpp)
  target_link_libraries(ktmbot-manager-release-criteria-test PRIVATE ktmbot_manager ktmbot_lib_gametypes)
  add_test(NAME module_manager_release_criteria COMMAND ktmbot-manager-release-criteria-test)
endif()
# Tiêu chí của contract kho bận ở manager (KiemTheMobile#275).
if(BUILD_TESTING)
  add_executable(ktmbot-manager-busy-criteria-test tests/busy_criteria_test.cpp)
  target_link_libraries(ktmbot-manager-busy-criteria-test PRIVATE ktmbot_manager ktmbot_lib_gametypes)
  add_test(NAME module_manager_busy_criteria COMMAND ktmbot-manager-busy-criteria-test)
endif()
