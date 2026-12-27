# Module gameplay/activities: luật chọn hoạt động và điều kiện tham gia.
add_library(ktmbot_gameplay_activities STATIC choose_activity.cpp)
target_compile_features(ktmbot_gameplay_activities PUBLIC cxx_std_20)
target_include_directories(ktmbot_gameplay_activities PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/contract")
target_link_libraries(ktmbot_gameplay_activities PUBLIC ktmcore::ktmcore)
if(BUILD_TESTING)
  add_ktmbot_gameplay_test(b5_eligibility tests/eligibility_test.cpp)
endif()
# Tiêu chí xong của contract farm quái (KiemTheMobile#331, AGENTS.md mục "Farm quái"). PR cài đặt bỏ cờ.
if(BUILD_TESTING AND KTMBOT_TRAIN_CRITERIA)
  add_executable(ktmbot-gameplay-train-criteria-test tests/train_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-train-criteria-test PRIVATE ktmbot_gameplay_activities)
  add_test(NAME module_gameplay_train_criteria COMMAND ktmbot-gameplay-train-criteria-test)
endif()
