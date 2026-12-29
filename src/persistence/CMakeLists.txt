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
  # Tiêu chí xong của contract bản config đang chạy (chạy ở mọi lần build).
  add_executable(ktmbot-persistence-running-criteria-test tests/running_criteria_test.cpp)
  target_link_libraries(ktmbot-persistence-running-criteria-test PRIVATE ktmbot_persistence)
  add_test(NAME module_persistence_running_criteria COMMAND ktmbot-persistence-running-criteria-test)
endif()
# Tiêu chí xong của contract di-nhu-client (đi như client thật).
if(BUILD_TESTING)
  add_executable(ktmbot-store-client-prediction-test tests/client_prediction_criteria_test.cpp)
  target_compile_features(ktmbot-store-client-prediction-test PRIVATE cxx_std_20)
  target_link_libraries(ktmbot-store-client-prediction-test PRIVATE SQLite::SQLite3 Threads::Threads)
  add_test(NAME store_client_prediction COMMAND ktmbot-store-client-prediction-test)
endif()
# Tiêu chí xong của contract thao tác treo (KiemTheMobile#250). PR cài đặt đã bỏ cờ
# KTMBOT_RECONCILE_CRITERIA, chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-persistence-release-criteria-test tests/release_criteria_test.cpp)
  target_link_libraries(ktmbot-persistence-release-criteria-test PRIVATE ktmbot_persistence)
  add_test(NAME module_persistence_release_criteria COMMAND ktmbot-persistence-release-criteria-test)
endif()
# Tiêu chí xong của contract trí nhớ qua lần khởi động lại (KiemTheMobile#363); PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_MEMORY_CRITERIA)
  add_executable(ktmbot-persistence-memory-criteria-test tests/memory_criteria_test.cpp)
  target_link_libraries(ktmbot-persistence-memory-criteria-test PRIVATE ktmbot_persistence SQLite::SQLite3)
  add_test(NAME module_persistence_memory_criteria COMMAND ktmbot-persistence-memory-criteria-test)
endif()
