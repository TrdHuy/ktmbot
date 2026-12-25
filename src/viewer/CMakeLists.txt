# Kênh xem (#228): cài đặt FeedHub và test cài đặt. Dùng thư viện chuẩn, socket POSIX và zlib.
add_library(ktmbot_viewer STATIC feed_hub.cpp snapshot.cpp)
# zlib (đã có trong repo) chỉ để đọc id trong body nén khi gộp ảnh chụp.
target_link_libraries(ktmbot_viewer PRIVATE ZLIB::ZLIB)
target_compile_features(ktmbot_viewer PUBLIC cxx_std_20)
# Chỉ contract/ là public (architecture §8 quy tắc 3); snapshot.hpp, testing.hpp là phần cài đặt.
target_include_directories(ktmbot_viewer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
if(BUILD_TESTING)
  add_executable(ktmbot-viewer-feed-hub-test tests/feed_hub_test.cpp)
  target_link_libraries(ktmbot-viewer-feed-hub-test PRIVATE ktmbot_viewer ZLIB::ZLIB)
  add_test(NAME viewer_feed_hub COMMAND ktmbot-viewer-feed-hub-test)
  add_executable(ktmbot-viewer-hub-fixture tests/hub_fixture.cpp)
  target_link_libraries(ktmbot-viewer-hub-fixture PRIVATE ktmbot_viewer)
  add_test(NAME viewer_hub_loopback COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/hub_loopback_test.py"
           "$<TARGET_FILE:ktmbot-viewer-hub-fixture>")
  # Tiêu chí xong của contract #237 (cờ khai báo ở CMakeLists.txt gốc); PR cài đặt bỏ điều kiện.
  if(KTMBOT_VIEWER_STATE_CRITERIA)
    add_executable(ktmbot-viewer-state-criteria-test tests/state_criteria_test.cpp)
    target_link_libraries(ktmbot-viewer-state-criteria-test PRIVATE ktmbot_viewer)
    add_test(NAME viewer_state_criteria COMMAND ktmbot-viewer-state-criteria-test)
  endif()
endif()
