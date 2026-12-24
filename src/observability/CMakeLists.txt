# Module observability: trace theo từng bot. Contract là public, phần cài đặt private.
add_library(ktmbot_observability STATIC make_trace_book.cpp make_journal_book.cpp)
target_include_directories(ktmbot_observability PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_compile_features(ktmbot_observability PUBLIC cxx_std_20)

if(BUILD_TESTING)
  add_executable(ktmbot-trace-test tests/trace_test.cpp)
  target_compile_features(ktmbot-trace-test PRIVATE cxx_std_20)
  add_test(NAME trace COMMAND ktmbot-trace-test)
  # Tiêu chí xong của contract nhật ký từng bot; PR cài đặt đã bỏ cờ KTMBOT_JOURNAL_CRITERIA, chạy ở mọi lần build.
  add_executable(ktmbot-observability-journal-criteria-test tests/journal_criteria_test.cpp)
  target_link_libraries(ktmbot-observability-journal-criteria-test PRIVATE ktmbot_observability)
  add_test(NAME module_observability_journal_criteria COMMAND ktmbot-observability-journal-criteria-test)
endif()
