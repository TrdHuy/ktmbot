# Module persistence: kho SQLite. Contract là public, phần cài đặt private.
add_library(ktmbot_persistence STATIC open_store.cpp)
target_include_directories(ktmbot_persistence PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_compile_features(ktmbot_persistence PUBLIC cxx_std_20)
target_link_libraries(ktmbot_persistence PRIVATE SQLite::SQLite3 Threads::Threads)

if(BUILD_TESTING)
  add_executable(ktmbot-store-test tests/store_test.cpp)
  target_compile_features(ktmbot-store-test PRIVATE cxx_std_20)
  target_link_libraries(ktmbot-store-test PRIVATE SQLite::SQLite3 Threads::Threads)
  add_test(NAME store COMMAND ktmbot-store-test)
endif()
# Tiêu chí xong của contract di-nhu-client (Evidence::client_prediction, RequestPhase::superseded): bật bằng
# -DKTMBOT_CLIENT_MOVE_CRITERIA=ON tới khi Store cài xong; PR cài đặt bỏ cờ.
option(KTMBOT_CLIENT_MOVE_CRITERIA "Chạy tiêu chí xong của contract di-nhu-client" OFF)
if(BUILD_TESTING AND KTMBOT_CLIENT_MOVE_CRITERIA)
  add_executable(ktmbot-store-client-prediction-test tests/client_prediction_criteria_test.cpp)
  target_compile_features(ktmbot-store-client-prediction-test PRIVATE cxx_std_20)
  target_link_libraries(ktmbot-store-client-prediction-test PRIVATE SQLite::SQLite3 Threads::Threads)
  add_test(NAME store_client_prediction COMMAND ktmbot-store-client-prediction-test)
endif()
