# Module gameplay: file lắp ráp brain.cpp cài make_brain, nối các module con qua contract của chúng.
add_library(ktmbot_gameplay STATIC brain.cpp judge.cpp town.cpp)
target_compile_features(ktmbot_gameplay PUBLIC cxx_std_20)
target_link_libraries(ktmbot_gameplay PUBLIC ktmbot_gameplay_quest ktmbot_gameplay_combat ktmbot_gameplay_survival
  ktmbot_gameplay_loot ktmbot_gameplay_social ktmbot_gameplay_economy ktmbot_gameplay_build ktmbot_gameplay_movement ktmbot_gameplay_mount ktmbot_gameplay_activities
  ktmbot_lib_gametypes ktmcore::ktmcore OpenSSL::Crypto)
if(BUILD_TESTING)
  # Bộ não với Outfitter, Crafter giả; config hành vi dựng từ config/ của repo (schema + mặc định).
  add_executable(ktmbot-gameplay-brain-test tests/brain_test.cpp)
  target_link_libraries(ktmbot-gameplay-brain-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_brain COMMAND ktmbot-gameplay-brain-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Tiêu chí xong của contract B5 cho bộ não: chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_B5_CRITERIA).
  add_executable(ktmbot-gameplay-army-test tests/army_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-army-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_army_criteria COMMAND ktmbot-gameplay-army-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Quái quá sức (KiemTheMobile#298, AGENTS.md mục cùng tên).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-too-strong-test tests/too_strong_test.cpp)
  target_link_libraries(ktmbot-gameplay-too-strong-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_too_strong COMMAND ktmbot-gameplay-too-strong-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Đội hạ trùm chính tuyến (KiemTheMobile#318).
  add_executable(ktmbot-gameplay-boss-party-test tests/boss_party_test.cpp)
  target_link_libraries(ktmbot-gameplay-boss-party-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_boss_party COMMAND ktmbot-gameplay-boss-party-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Ba bot với chính tuyến, Hunter, Squad, Follower thật trên một server giả chung.
  add_executable(ktmbot-gameplay-boss-party-sim-test tests/boss_party_sim_test.cpp)
  target_link_libraries(ktmbot-gameplay-boss-party-sim-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_boss_party_sim COMMAND ktmbot-gameplay-boss-party-sim-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Bị quái khác chắn đòn thì nhường lượt rồi tự thử lại (KiemTheMobile#276).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-blocked-quest-test tests/blocked_quest_test.cpp)
  target_link_libraries(ktmbot-gameplay-blocked-quest-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_blocked_quest COMMAND ktmbot-gameplay-blocked-quest-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Tiêu chí xong của contract B6 cho bộ não (AGENTS.md mục "Contract B6").
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-b6-test tests/b6_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-b6-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_b6_criteria COMMAND ktmbot-gameplay-b6-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# KiemTheMobile#243: giữa lượt mua, mặc, cường hóa thì hoạt động không chen bước đi (Outfitter thật, Buyer và hoạt động giả).
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-outfit-turn-test tests/outfit_turn_test.cpp)
  target_link_libraries(ktmbot-gameplay-outfit-turn-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_outfit_turn COMMAND ktmbot-gameplay-outfit-turn-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # KiemTheMobile#380: túi hết ô, hết thức ăn thì đi ghép Huyền Tinh rồi mua được (Sống sót, Outfitter, Buyer, Mover thật).
  add_executable(ktmbot-gameplay-compose-supply-test tests/compose_supply_test.cpp)
  target_link_libraries(ktmbot-gameplay-compose-supply-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_compose_supply COMMAND ktmbot-gameplay-compose-supply-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # KiemTheMobile#283: server bỏ im lặng lệnh ăn, uống (Sống sót thật, server giả bỏ gói khi bị khống chế hoặc bấm quá dày).
  add_executable(ktmbot-gameplay-item-timeout-test tests/item_timeout_test.cpp)
  target_link_libraries(ktmbot-gameplay-item-timeout-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_item_timeout COMMAND ktmbot-gameplay-item-timeout-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Tiêu chí xong của contract thao tác treo (KiemTheMobile#250). PR cài đặt đã bỏ cờ
# KTMBOT_RECONCILE_CRITERIA, chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-judge-criteria-test tests/judge_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-judge-criteria-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_judge_criteria COMMAND ktmbot-gameplay-judge-criteria-test)
endif()
# Tiêu chí xong của contract Hải Tặc cho bộ não.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-pirate-test tests/pirate_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-pirate-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_pirate_criteria COMMAND ktmbot-gameplay-pirate-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Tiêu chí xong của contract thú cưỡi cho bộ não (KiemTheMobile#287): Rider, Mover, Hunter, Sống sót thật với server giả.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-mount-brain-test tests/mount_criteria_test.cpp)
  target_link_libraries(ktmbot-gameplay-mount-brain-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_mount_brain COMMAND ktmbot-gameplay-mount-brain-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Ngựa được tặng, hết hạn lúc đang cưỡi (#304, #305): Outfitter thật.
  add_executable(ktmbot-gameplay-mount-gift-test tests/mount_gift_test.cpp)
  target_link_libraries(ktmbot-gameplay-mount-gift-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_mount_gift COMMAND ktmbot-gameplay-mount-gift-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Nhận quà hằng ngày (KiemTheMobile#386): bộ não chỉ cho nhận lúc rảnh tay, và một lần nhận dở không chặn hồi sinh, ăn uống.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-gifts-brain-test tests/gifts_brain_test.cpp)
  target_link_libraries(ktmbot-gameplay-gifts-brain-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_gifts_brain COMMAND ktmbot-gameplay-gifts-brain-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
# Thiên Võ Đường trong bộ não (KiemTheMobile#517): không có gói 50155 thì y như cũ, trong chuỗi chỉ hoạt động dojo được lượt.
if(BUILD_TESTING)
  add_executable(ktmbot-gameplay-dojo-brain-test tests/dojo_brain_test.cpp)
  target_link_libraries(ktmbot-gameplay-dojo-brain-test PRIVATE ktmbot_gameplay)
  add_test(NAME module_gameplay_dojo_brain COMMAND ktmbot-gameplay-dojo-brain-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
endif()
