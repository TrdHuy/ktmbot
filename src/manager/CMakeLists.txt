# Module manager: admin HTTP API. Contract là public, phần cài đặt private.
# Không link persistence: manager chỉ thấy contracts::Store.
add_library(ktmbot_manager STATIC server.cpp)
target_include_directories(ktmbot_manager PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_compile_features(ktmbot_manager PUBLIC cxx_std_20)
target_link_libraries(ktmbot_manager PRIVATE Threads::Threads)

if(BUILD_TESTING)
  add_test(NAME manager_http COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/manager_http_test.py" "$<TARGET_FILE:ktmbot-manager>")
endif()
