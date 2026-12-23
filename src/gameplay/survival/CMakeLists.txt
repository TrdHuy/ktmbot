# Module gameplay/survival: hồi sinh, ngồi hồi, bình máu, thức ăn, mua lại thức ăn qua Buyer.
add_library(ktmbot_gameplay_survival STATIC survival.cpp)
target_compile_features(ktmbot_gameplay_survival PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay_survival PUBLIC ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-survival-impl-test tests/survival_test.cpp)
  target_link_libraries(ktmbot-gameplay-survival-impl-test PRIVATE ktmbot_gameplay_survival)
  add_test(NAME module_gameplay_survival_impl COMMAND ktmbot-gameplay-survival-impl-test)
endif()
