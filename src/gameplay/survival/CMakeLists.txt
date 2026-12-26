# Module gameplay/survival: hồi sinh, ngồi hồi, bình máu, thức ăn, mua lại thức ăn và bình qua Buyer.
add_library(ktmbot_gameplay_survival STATIC survival.cpp rules.cpp)
target_compile_features(ktmbot_gameplay_survival PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_survival PUBLIC ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-survival-impl-test tests/survival_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-impl-test PRIVATE ktmbot_gameplay_survival)
  # Fixture config hành vi (tests/behavior_fixture.hpp): schema và mặc định của đúng bản repo.
  target_compile_definitions(ktmbot-gameplay-survival-impl-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_survival_impl COMMAND ktmbot-gameplay-survival-impl-test)
  # Tiêu chí xong của contract B4 (quy tắc thuần trong contract/survival.hpp), chạy ở mọi lần build.
  add_executable(ktmbot-gameplay-survival-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-b4-criteria-test PRIVATE ktmbot_gameplay_survival)
  add_test(NAME module_gameplay_survival_b4_criteria COMMAND ktmbot-gameplay-survival-b4-criteria-test)
  # Tiêu chí xong của contract nội lực (chạy ở mọi lần build).
  add_executable(ktmbot-gameplay-survival-mana-criteria-test tests/mana_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-mana-criteria-test PRIVATE ktmbot_gameplay_survival)
  target_compile_definitions(ktmbot-gameplay-survival-mana-criteria-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_survival_mana_criteria COMMAND ktmbot-gameplay-survival-mana-criteria-test)
endif()
# Tiêu chí xong của contract thua thì mạnh lên (KiemTheMobile#308). Bật bằng KTMBOT_STRONGER_CRITERIA; PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_STRONGER_CRITERIA)
  add_executable(ktmbot-gameplay-survival-stronger-test tests/stronger_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-stronger-test PRIVATE ktmbot_gameplay_survival)
  target_compile_definitions(ktmbot-gameplay-survival-stronger-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${PROJECT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${PROJECT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME module_gameplay_survival_stronger COMMAND ktmbot-gameplay-survival-stronger-test)
endif()
