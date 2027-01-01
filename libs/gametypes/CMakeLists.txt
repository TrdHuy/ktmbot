# Thư viện libs/gametypes (architecture §8 quy tắc 9): độc lập hoàn toàn, không link thư viện nào khác trong libs/.
# Chỉ src/contract/ là public; xml.*, lua_syntax.*, lua.*, travel.*, json.*, load.cpp, behavior_config.cpp là phần cài
# đặt. Ngoài ktmcore chỉ dùng OpenSSL (SHA-256).
add_library(ktmbot_lib_gametypes STATIC src/load.cpp src/lua_syntax.cpp src/lua.cpp src/item_use.cpp src/travel.cpp src/xml.cpp
            src/json.cpp src/behavior_config.cpp)
target_include_directories(ktmbot_lib_gametypes PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/contract")
target_link_libraries(ktmbot_lib_gametypes PUBLIC ktmcore::ktmcore PRIVATE OpenSSL::Crypto)
target_compile_features(ktmbot_lib_gametypes PUBLIC cxx_std_20)
if(BUILD_TESTING)
  foreach(name contract services_contract gamedata_contract control)
    add_executable(ktmbot-lib-gametypes-${name}-test src/tests/${name}_test.cpp)
    target_link_libraries(ktmbot-lib-gametypes-${name}-test PRIVATE ktmbot_lib_gametypes)
    add_test(NAME lib_gametypes_${name} COMMAND ktmbot-lib-gametypes-${name}-test)
  endforeach()
  add_executable(ktmbot-gamedata-load-test src/tests/load_test.cpp)
  target_link_libraries(ktmbot-gamedata-load-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_load COMMAND ktmbot-gamedata-load-test)
  # Đo trên config server thật khi có; không có thì CTest ghi là bỏ qua (mã thoát 77).
  set(KTMBOT_SERVER_CONFIG "" CACHE PATH "Thư mục resources/Config của server để chạy gamedata_real_config")
  add_executable(ktmbot-gamedata-real-config-probe src/tests/real_config_probe.cpp)
  target_link_libraries(ktmbot-gamedata-real-config-probe PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_real_config COMMAND ktmbot-gamedata-real-config-probe ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_real_config PROPERTIES SKIP_RETURN_CODE 77)
  # Tiêu chí xong của contract config hành vi (schema, hợp nhất default → world → group → bot, ghi nguyên tử, không có
  # giá trị mặc định trong code): chạy ở mọi lần build.
  add_executable(ktmbot-gamedata-behavior-test src/tests/behavior_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-behavior-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME lib_gametypes_behavior_config
           COMMAND ktmbot-gamedata-behavior-test "${CMAKE_CURRENT_SOURCE_DIR}/../../config")
  # Tiêu chí xong của contract B3: phái, kỹ năng, dịch vụ từ LuaScripts thu nhỏ.
  add_executable(ktmbot-gamedata-b3-test src/tests/b3_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-b3-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_b3 COMMAND ktmbot-gamedata-b3-test)
  # Bộ đọc tĩnh Lua: mẫu có trong LuaScripts thật (elseif, hội thoại con) và mẫu phải bỏ.
  add_executable(ktmbot-gamedata-lua-test src/tests/lua_test.cpp)
  target_link_libraries(ktmbot-gamedata-lua-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_lua COMMAND ktmbot-gamedata-lua-test)
  # Tiêu chí xong của contract B4: vật phẩm, cửa hàng, giá trị trang bị, chế đồ, hồi sinh từ config thu nhỏ.
  add_executable(ktmbot-gamedata-b4-test src/tests/b4_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-b4-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_b4 COMMAND ktmbot-gamedata-b4-test)
  # Tiêu chí xong của contract đi đường an toàn (map_spawns, dịch vụ travel từ Lua): chạy ở mọi lần build.
  add_executable(ktmbot-gamedata-travel-test src/tests/travel_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-travel-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_travel COMMAND ktmbot-gamedata-travel-test)
  # Tiêu chí xong của contract nội lực: SkillDef::cost_type, SkillDef::cost theo cấp như server (chạy ở mọi lần build).
  add_executable(ktmbot-gamedata-skill-cost-test src/tests/skill_cost_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-skill-cost-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_skill_cost COMMAND ktmbot-gamedata-skill-cost-test)
  # Tiêu chí xong của contract B5 (Nghĩa Quân): GameData::quests_of_kind từ SystemTasks.xml. Chạy ở mọi lần build (PR
  # cài đặt đã bỏ cờ KTMBOT_B5_CRITERIA cho cả gamedata_army, module_gameplay_quest_army_criteria,
  # module_gameplay_army_criteria).
  add_executable(ktmbot-gamedata-army-test src/tests/army_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-army-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_army COMMAND ktmbot-gamedata-army-test)
endif()
# Tiêu chí xong của contract hái vật (điểm thu thập từ GrowPoints.xml, AGENTS.md mục "Điểm thu thập").
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-gather-test src/tests/gather_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-gather-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_gather COMMAND ktmbot-gamedata-gather-test)
  # Ca config thật (nhiệm vụ 199 và mọi nhiệm vụ thu thập của chính tuyến): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
  add_executable(ktmbot-gamedata-gather-real-config-test src/tests/gather_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-gather-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_gather_real_config COMMAND ktmbot-gamedata-gather-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_gather_real_config PROPERTIES SKIP_RETURN_CODE 77)
  # Tiêu chí xong của contract B6: MapInfo::team từ thẻ <Team> của MapSetting.xml (src/AGENTS.md).
  add_executable(ktmbot-gamedata-team-map-test src/tests/team_map_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-team-map-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_team_map COMMAND ktmbot-gamedata-team-map-test)
endif()
# Tiêu chí xong của contract trang-bi-theo-cap (ItemDef::basic từ ListBasicProp): PR cài đặt đã bỏ cờ
# KTMBOT_GEAR_CRITERIA cho gamedata_gear, module_gameplay_economy_gear_criteria, module_gameplay_economy_gear_real_config;
# chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-gear-test src/tests/gear_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-gear-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_gear COMMAND ktmbot-gamedata-gear-test)
endif()
# Tiêu chí xong của contract do-danh-vong: bộ đọc (gamedata_repute); economy ở src/gameplay/economy/CMakeLists.txt.
# Đã cài đặt (feat/do-danh-vong), đã bỏ cờ KTMBOT_REPUTE_CRITERIA.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-repute-test src/tests/repute_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-repute-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_repute COMMAND ktmbot-gamedata-repute-test)
endif()
# Tiêu chí xong của contract dùng vật phẩm tại chỗ (consume dùng thẳng từ :OnUse, AGENTS.md mục "Dùng vật phẩm tại chỗ").
# PR cài đặt đã bỏ cờ KTMBOT_USE_ITEM_CRITERIA cho gamedata_use_item, gamedata_use_item_real_config,
# module_gameplay_quest_use_item, module_gameplay_quest_use_item_real_config; chạy ở mọi lần build.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-use-item-test src/tests/use_item_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-use-item-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_use_item COMMAND ktmbot-gamedata-use-item-test)
  # Ca config thật (nhiệm vụ 236 và mọi nhiệm vụ use_item của chính tuyến): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
  add_executable(ktmbot-gamedata-use-item-real-config-test src/tests/use_item_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-use-item-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_use_item_real_config COMMAND ktmbot-gamedata-use-item-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_use_item_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Máu quái (AGENTS.md mục "Máu quái").
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-monster-hp-test src/tests/monster_hp_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-monster-hp-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_monster_hp COMMAND ktmbot-gamedata-monster-hp-test)
endif()
# Bình Tinh Anh, Thủ Lĩnh rơi (KiemTheMobile#330, #331).
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-energy-drop-test src/tests/energy_drop_load_test.cpp)
  target_link_libraries(ktmbot-gamedata-energy-drop-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_energy_drop COMMAND ktmbot-gamedata-energy-drop-test)
endif()
# Bình tinh lực, hoạt lực và rương (KiemTheMobile#331, AGENTS.md mục cùng tên). Ca config thật: không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-item-use-script-test src/tests/item_use_script_test.cpp)
  target_link_libraries(ktmbot-gamedata-item-use-script-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_item_use_script COMMAND ktmbot-gamedata-item-use-script-test)
  add_executable(ktmbot-gamedata-energy-real-config-test src/tests/energy_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-energy-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_energy_real_config COMMAND ktmbot-gamedata-energy-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_energy_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tiêu Dao Cốc trên config thật (KiemTheMobile#387; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-xoyo-real-config-test src/tests/xoyo_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-xoyo-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_xoyo_real_config COMMAND ktmbot-gamedata-xoyo-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_xoyo_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Du Long Các trên config thật (KiemTheMobile#389): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-you-long-real-config-test src/tests/you_long_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-you-long-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_you_long_real_config COMMAND ktmbot-gamedata-you-long-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_you_long_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Thương Hội trên config thật (KiemTheMobile#388): không đặt KTMBOT_SERVER_CONFIG, hoặc server chưa có FirmTask.xml thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-firm-real-config-test src/tests/firm_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-firm-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_firm_real_config COMMAND ktmbot-gamedata-firm-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_firm_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tần Lăng trên config thật (KiemTheMobile#397): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-emperor-tomb-real-config-test src/tests/emperor_tomb_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-emperor-tomb-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_emperor_tomb_real_config COMMAND ktmbot-gamedata-emperor-tomb-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_emperor_tomb_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Vượt ải gia tộc trên config thật (KiemTheMobile#395; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-family-fuben-real-config-test src/tests/family_fuben_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-family-fuben-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_family_fuben_real_config COMMAND ktmbot-gamedata-family-fuben-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_family_fuben_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Bí Cảnh trên config thật (KiemTheMobile#392; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-mi-jing-real-config-test src/tests/mi_jing_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-mi-jing-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_mi_jing_real_config COMMAND ktmbot-gamedata-mi-jing-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_mi_jing_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Bạch Hổ Đường trên config thật (KiemTheMobile#394; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-bai-hu-tang-real-config-test src/tests/bai_hu_tang_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-bai-hu-tang-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_bai_hu_tang_real_config COMMAND ktmbot-gamedata-bai-hu-tang-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_bai_hu_tang_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
# Tống Kim trên config thật (KiemTheMobile#390): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-song-jin-real-config-test src/tests/song_jin_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-song-jin-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_song_jin_real_config COMMAND ktmbot-gamedata-song-jin-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_song_jin_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Quân doanh trên config thật (KiemTheMobile#396; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-military-camp-real-config-test src/tests/military_camp_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-military-camp-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_military_camp_real_config COMMAND ktmbot-gamedata-military-camp-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_military_camp_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Tranh đoạt lãnh thổ trên config thật (KiemTheMobile#398; ca config thu nhỏ ở gamedata_travel): không đặt KTMBOT_SERVER_CONFIG thì bỏ qua.
if(BUILD_TESTING)
  add_executable(ktmbot-gamedata-guild-war-real-config-test src/tests/guild_war_real_config_test.cpp)
  target_link_libraries(ktmbot-gamedata-guild-war-real-config-test PRIVATE ktmbot_lib_gametypes)
  add_test(NAME gamedata_guild_war_real_config COMMAND ktmbot-gamedata-guild-war-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(gamedata_guild_war_real_config PROPERTIES SKIP_RETURN_CODE 77)
endif()
