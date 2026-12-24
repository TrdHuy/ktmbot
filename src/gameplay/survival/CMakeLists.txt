# Module gameplay/survival: hồi sinh, ngồi hồi, bình máu, thức ăn, mua lại thức ăn qua Buyer.
add_library(ktmbot_gameplay_survival STATIC survival.cpp)
target_compile_features(ktmbot_gameplay_survival PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_survival PUBLIC ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-survival-impl-test tests/survival_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-impl-test PRIVATE ktmbot_gameplay_survival)
  add_test(NAME module_gameplay_survival_impl COMMAND ktmbot-gameplay-survival-impl-test)
endif()
# Tiêu chí xong của contract B4 (quy tắc thuần trong contract/survival.hpp). Tắt mặc định vì chưa có cài đặt;
# PR cài đặt bỏ điều kiện KTMBOT_B4_CRITERIA để test chạy ở mọi lần build.
option(KTMBOT_B4_CRITERIA "Build và chạy test tiêu chí xong của contract B4" OFF)
if(BUILD_TESTING AND KTMBOT_B4_CRITERIA)
  add_executable(ktmbot-gameplay-survival-b4-criteria-test tests/b4_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-b4-criteria-test PRIVATE ktmbot_gameplay_survival)
  add_test(NAME module_gameplay_survival_b4_criteria COMMAND ktmbot-gameplay-survival-b4-criteria-test)
endif()
