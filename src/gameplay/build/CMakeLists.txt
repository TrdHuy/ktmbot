# gameplay/build: vào phái (B3), điểm tiềm năng, kỹ năng. make_builder cài ở builder.cpp.
add_library(ktmbot_gameplay_build STATIC builder.cpp)
target_compile_features(ktmbot_gameplay_build PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_build PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b3_rules tests/rules_test.cpp)
  add_ktmbot_gameplay_test(b3_core tests/core_test.cpp)
  add_ktmbot_gameplay_test(b3_attribute_session tests/attribute_session_test.cpp)
endif()
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-build-impl-test tests/builder_test.cpp)
  target_link_libraries(ktmbot-gameplay-build-impl-test PRIVATE ktmbot_gameplay_build)
  add_test(NAME module_gameplay_build_impl COMMAND ktmbot-gameplay-build-impl-test)
  # Config hành vi của test dựng từ schema và mặc định thật (tests/behavior_fixture.hpp).
  target_compile_definitions(ktmbot-gameplay-build-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
endif()
# Tiêu chí xong của contract B3 (quy tắc thuần trong contract/build.hpp), chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-build-b3-criteria-test tests/b3_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-build-b3-criteria-test PRIVATE ktmbot_gameplay_build)
  add_test(NAME module_gameplay_build_b3_criteria COMMAND ktmbot-gameplay-build-b3-criteria-test)
endif()
# Tiêu chí xong của contract bảng kỹ năng (KiemTheMobile#340). Bật bằng KTMBOT_SKILL_PANEL_CRITERIA; PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_SKILL_PANEL_CRITERIA)
  add_executable(ktmbot-gameplay-build-skill-points-criteria-test tests/skill_points_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-build-skill-points-criteria-test PRIVATE ktmbot_gameplay_build)
  add_test(NAME module_gameplay_build_skill_points_criteria COMMAND ktmbot-gameplay-build-skill-points-criteria-test)
endif()
