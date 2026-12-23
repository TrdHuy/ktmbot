# Module gameplay: file lắp ráp brain.cpp cài make_brain, nối các module con qua contract của chúng.
add_library(ktmbot_gameplay STATIC brain.cpp)
target_compile_features(ktmbot_gameplay PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay PUBLIC ktmbot_gameplay_quest ktmbot_gameplay_combat ktmbot_gameplay_survival
  ktmbot_gameplay_loot ktmbot_gameplay_economy ktmbot_gameplay_build ktmbot_gameplay_movement ktmbot_gameplay_activities
  ktmcore::ktmcore OpenSSL::Crypto)
