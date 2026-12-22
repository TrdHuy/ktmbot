# gameplay/build: điểm tiềm năng, kỹ năng, tiến trình. Contract ở #26; make_builder cài ở PR sau, module còn "đang chuyển".
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b3_rules tests/rules_test.cpp)
  add_ktmbot_gameplay_test(b3_core tests/core_test.cpp)
  add_ktmbot_gameplay_test(b3_attribute_session tests/attribute_session_test.cpp)
endif()
