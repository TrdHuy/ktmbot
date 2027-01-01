cmake_minimum_required(VERSION 3.20)
project(ktmbot_poc LANGUAGES CXX)
set(KTMCORE_SOURCE_DIR "" CACHE PATH "Path to ktmcore source checkout")
if(NOT KTMCORE_SOURCE_DIR)
  message(FATAL_ERROR "Set -DKTMCORE_SOURCE_DIR to latest ktmcore checkout")
endif()
add_subdirectory("${KTMCORE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/ktmcore-build" EXCLUDE_FROM_ALL)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL_PC REQUIRED IMPORTED_TARGET libcurl)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_executable(ktmbot-login-poc app/poc/main.cpp)
target_compile_features(ktmbot-login-poc PRIVATE cxx_std_20)
target_link_libraries(ktmbot-login-poc PRIVATE ktmcore::ktmcore PkgConfig::CURL_PC OpenSSL::Crypto ZLIB::ZLIB)
add_executable(ktmbot-pool-poc app/poc/pool.cpp)
target_compile_features(ktmbot-pool-poc PRIVATE cxx_std_20)
target_link_libraries(ktmbot-pool-poc PRIVATE ktmcore::ktmcore PkgConfig::CURL_PC OpenSSL::Crypto ZLIB::ZLIB)
# Standalone headless Bot Manager (control plane) + asynchronous pooled worker.
add_executable(ktmbot-manager app/ktmbot-manager.cpp)
target_compile_features(ktmbot-manager PRIVATE cxx_std_20)
target_link_libraries(ktmbot-manager PRIVATE ktmbot_manager ktmbot_persistence)
# Chương trình manager mở thư mục config hành vi (open_behavior_files của libs/gametypes) rồi đưa cho manager.
# Chương trình ở app/ chỉ gọi run_worker; file lắp ráp gốc src/worker_app.cpp dựng các module con
# (persistence, session, observability, gameplay, viewer) rồi gọi worker::run. Target module link ở cuối file.
add_executable(ktmbot-worker app/ktmbot-worker.cpp src/worker_app.cpp)
target_compile_features(ktmbot-worker PRIVATE cxx_std_20)
target_link_libraries(ktmbot-worker PRIVATE ktmcore::ktmcore PkgConfig::CURL_PC OpenSSL::Crypto ZLIB::ZLIB SQLite::SQLite3 Threads::Threads)
include(CTest)
# Tiêu chí của contract rao tìm tổ đội (KiemTheMobile#467, src/gameplay/social/AGENTS.md); PR cài đặt bỏ cờ.
option(KTMBOT_SHOUT_CRITERIA "Build ca tiêu chí của contract rao tìm tổ đội" OFF)
# Tiêu chí của contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, src/gameplay/{social,activities,quest}/AGENTS.md); PR cài đặt bỏ cờ.
option(KTMBOT_HELP_CRITERIA "Build ca tiêu chí của contract nhờ giúp, đi giúp qua chat" OFF)
# Thư viện dùng chung (architecture §8 quy tắc 9): dựng trước module của src/.
add_subdirectory(libs/gametypes)
# Kênh xem (#228): module src/viewer; chỉ file lắp ráp gốc dùng nó.
add_subdirectory(src/viewer)
target_link_libraries(ktmbot-worker PRIVATE ktmbot_viewer)
# Gốc (worker_app.cpp) nạp GameData (libs/gametypes) rồi đưa vào worker.
target_link_libraries(ktmbot-worker PRIVATE ktmbot_lib_gametypes)
target_link_libraries(ktmbot-manager PRIVATE ktmbot_lib_gametypes)

if(BUILD_TESTING)
  add_test(NAME gamedb_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/gamedb_oracle_test.py")
  add_test(NAME wire_money_audit COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/wire_money_audit_test.py")
  add_test(NAME food_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/food_oracle_test.py")
  add_test(NAME recovery_source COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery_source_test.py")
  add_test(NAME recovery_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery_oracle_test.py")
  add_test(NAME recovery_harness COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery_harness_test.py")
  add_test(NAME loot_source COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/loot_source_test.py")
  add_test(NAME loot_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/loot_oracle_test.py")
  add_test(NAME loot_harness COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/loot_harness_test.py")
  add_test(NAME potion_source COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/quest_potion_source_test.py")
  add_test(NAME potion_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/potion_oracle_test.py")
  add_test(NAME supply_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/supply_oracle_test.py")
  add_test(NAME movement_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/movement_oracle_test.py")
  add_test(NAME b1_harness COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/b1_harness_test.py")
  add_test(NAME movement_fault_harness COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/movement_fault_harness_test.py")
  add_test(NAME hunt_source_guard COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/hunt_source_guard_test.py")
  # Test bảo vệ contract luôn ở trong game: không còn đường nào tự đăng nhập lại (trừ tắt/bật trên dashboard).
  add_test(NAME in_game_guard COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/in_game_guard_test.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME dashboard COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/dashboard_test.py" "$<TARGET_FILE:ktmbot-manager>" "$<TARGET_FILE:ktmbot-worker>")
  # Tiêu chí xong của contract nhật ký từng bot: Source đọc nhật ký, API, giao diện, worker thật ghi nhật ký.
  add_test(NAME dashboard_journal_criteria COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/dashboard_journal_test.py" "$<TARGET_FILE:ktmbot-manager>" "$<TARGET_FILE:ktmbot-worker>")
  add_test(NAME dashboard_watch COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/watch_test.py")
  add_test(NAME dashboard_control_criteria COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/watch_control_test.py")
  # Điều khiển bot qua đúng đường thật: client dòng lệnh, dashboard, worker thật, server game giả đọc từng byte.
  add_test(NAME control_end_to_end COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/control_end_to_end_test.py" "$<TARGET_FILE:ktmbot-worker>")
  set_tests_properties(control_end_to_end PROPERTIES TIMEOUT 180)
  # Dashboard nghe https:// (tls_cert/tls_key): trang xem live dùng wss, cổng http vẫn dùng ws.
  add_test(NAME dashboard_https COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/dashboard_https_test.py")
  # Trang tải bản client (KiemTheMobile#312): lệnh đăng/ngừng dùng/ghim với SDK giả, API tải APK, mã QR.
  add_test(NAME client_release COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/client_release_test.py")
  add_test(NAME web_client COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/web_client_test.py")
  # Trang /videos: video các lượt quay bot (KiemTheMobile#366).
  add_test(NAME dashboard_videos COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/videos_test.py")
  # Trang /agents: ghép PR, ticket, phiên; bảng tin và hook; chỉ thiết bị của Owner được ra lệnh.
  add_test(NAME dashboard_agents COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/agents_test.py")
  # Đọc log worker theo định dạng hiện tại (main-hunt=HIT skill=, main-route=PLAN, behavior-config=...), mẫu log thật.
  add_test(NAME worker_log COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/worker_log_test.py")
  # Contract config hành vi (config/README.md): schema đúng tập con đã chốt, không có giá trị mặc định.
  add_test(NAME behavior_schema COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/behavior_schema_test.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  # Giá trị mặc định (owner duyệt): đủ khóa, đúng schema.
  add_test(NAME behavior_default COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/behavior_default_test.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  # Tiêu chí xong theo module (config/README.md bước 8): không còn hằng số hành vi trong code; mọi module, mọi lần build.
  add_test(NAME behavior_hardcode COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/behavior_hardcode_test.py" "${CMAKE_CURRENT_SOURCE_DIR}")
  add_executable(ktmbot-contracts-test tests/contracts_test.cpp)
  target_compile_features(ktmbot-contracts-test PRIVATE cxx_std_20)
  target_include_directories(ktmbot-contracts-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  add_test(NAME contracts COMMAND ktmbot-contracts-test)
  # Kênh xem (#228): test contract; test cài đặt nằm trong src/viewer/CMakeLists.txt.
  add_executable(ktmbot-viewer-contract-test src/viewer/tests/contract_test.cpp)
  target_compile_features(ktmbot-viewer-contract-test PRIVATE cxx_std_20)
  add_test(NAME viewer_contract COMMAND ktmbot-viewer-contract-test)
  # Section B integration: actual feature tests, compiled against the same core.
  function(add_ktmbot_gameplay_test name source)
    add_executable(ktmbot-${name}-test "${source}")
    target_compile_features(ktmbot-${name}-test PRIVATE cxx_std_20)
    target_include_directories(ktmbot-${name}-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(ktmbot-${name}-test PRIVATE ktmbot_gameplay_activities ktmcore::ktmcore)
    add_test(NAME ${name} COMMAND ktmbot-${name}-test)
  endfunction()
  add_ktmbot_gameplay_test(b1_movement tests/gameplay/b1_movement.cpp)
  add_ktmbot_gameplay_test(b1_combat tests/gameplay/b1_combat.cpp)
  add_ktmbot_gameplay_test(b1_potions tests/gameplay/b1_potions.cpp)
  target_link_libraries(ktmbot-b1_potions-test PRIVATE OpenSSL::Crypto SQLite::SQLite3)
  add_ktmbot_gameplay_test(b1_loot tests/gameplay/b1_loot.cpp)
  add_ktmbot_gameplay_test(b1_loot_session tests/gameplay/b1_loot_session.cpp)
  add_ktmbot_gameplay_test(b1_core tests/gameplay/b1_core.cpp)
  # Đường qua cổng trên config server thật (map 101, đường 6 -> 38 cấp 12); không có config thì bỏ qua (77).
  add_ktmbot_gameplay_test(route_real_config tests/gameplay/route_real_config.cpp)
  target_link_libraries(ktmbot-route_real_config-test PRIVATE ktmbot_lib_gametypes)
  set_tests_properties(route_real_config PROPERTIES SKIP_RETURN_CODE 77)
  set_property(TEST route_real_config PROPERTY ENVIRONMENT "KTMBOT_SERVER_CONFIG=${KTMBOT_SERVER_CONFIG}")
  # Từ cổng phe tới Chủ Thương Hội giữa map trận Tống Kim (KiemTheMobile#466); không có config thì bỏ qua (77).
  add_executable(ktmbot-battle-npc-real-config-test tests/gameplay/battle_npc_real_config.cpp)
  target_include_directories(ktmbot-battle-npc-real-config-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(ktmbot-battle-npc-real-config-test PRIVATE ktmbot_gameplay_activities ktmbot_gameplay_quest ktmbot_lib_gametypes ktmcore::ktmcore)
  add_test(NAME battle_npc_real_config COMMAND ktmbot-battle-npc-real-config-test ${KTMBOT_SERVER_CONFIG})
  set_tests_properties(battle_npc_real_config PROPERTIES SKIP_RETURN_CODE 77)
  add_ktmbot_gameplay_test(b1_hunt_cooldown tests/gameplay/hunt_cooldown.cpp)
  add_ktmbot_gameplay_test(b1_grid tests/gameplay/b1_grid.cpp)
  add_ktmbot_gameplay_test(b1_ordinary_recovery tests/gameplay/b1_ordinary_recovery.cpp)
  add_ktmbot_gameplay_test(b2_quest tests/gameplay/b2_quest_test.cpp)
  add_ktmbot_gameplay_test(b2_observed tests/gameplay/b2_observed_test.cpp)
  add_ktmbot_gameplay_test(b2_mainline tests/gameplay/b2_mainline.cpp)
  add_executable(ktmbot-gameplay-intent-test tests/gameplay_intent_test.cpp)
  target_compile_features(ktmbot-gameplay-intent-test PRIVATE cxx_std_20)
  target_link_libraries(ktmbot-gameplay-intent-test PRIVATE SQLite::SQLite3 Threads::Threads)
  add_test(NAME gameplay_intent COMMAND ktmbot-gameplay-intent-test)
  add_ktmbot_gameplay_test(gameplay_projection tests/gameplay_projection_test.cpp)
  target_link_libraries(ktmbot-gameplay_projection-test PRIVATE ZLIB::ZLIB)
  # Cây module (architecture §8): mỗi module có target contract INTERFACE và test contract riêng.
  # Cổng kiến trúc architecture_gate (§8.1) ép quy tắc trên mọi module của src/ và libs/.
  file(GLOB_RECURSE KTMBOT_MODULE_AGENTS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/src" CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*/AGENTS.md")
  foreach(agents ${KTMBOT_MODULE_AGENTS})
    get_filename_component(module "${agents}" DIRECTORY)
    string(REPLACE "/" "_" target "${module}")
    add_library(ktmbot_${target}_contract INTERFACE)
    target_include_directories(ktmbot_${target}_contract INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src/${module}/contract")
    target_link_libraries(ktmbot_${target}_contract INTERFACE ktmcore::ktmcore)
    target_compile_features(ktmbot_${target}_contract INTERFACE cxx_std_20)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${module}/tests/contract_test.cpp")
      add_executable(ktmbot-module-${target}-test "src/${module}/tests/contract_test.cpp")
      target_link_libraries(ktmbot-module-${target}-test PRIVATE ktmbot_${target}_contract)
      add_test(NAME module_${target} COMMAND ktmbot-module-${target}-test)
    endif()
  endforeach()
  add_executable(ktmbot-module-src-test src/tests/contract_test.cpp)
  target_include_directories(ktmbot-module-src-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/contract")
  target_link_libraries(ktmbot-module-src-test PRIVATE ktmcore::ktmcore)
  target_compile_features(ktmbot-module-src-test PRIVATE cxx_std_20)
  add_test(NAME module_src COMMAND ktmbot-module-src-test)
  add_test(NAME architecture_gate COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/architecture_gate.py" "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Module đã chuyển (mỗi module tự khai báo target và test trong CMakeLists.txt của nó).
add_subdirectory(src/session)
add_subdirectory(src/persistence)
add_subdirectory(src/observability)
add_subdirectory(src/manager)
# worker: vòng run(ports, world); worker_app.cpp đưa các port vào.
add_subdirectory(src/worker)
add_subdirectory(src/gameplay/activities)
add_subdirectory(src/gameplay/economy)
add_subdirectory(src/gameplay/build)
add_subdirectory(src/gameplay/social)
# Bộ não gameplay (make_brain) và các module con chưa có CMakeLists riêng trước bước 4.
add_subdirectory(src/gameplay/mount)
add_subdirectory(src/gameplay/movement)
add_subdirectory(src/gameplay/combat)
add_subdirectory(src/gameplay/loot)
add_subdirectory(src/gameplay/survival)
add_subdirectory(src/gameplay/quest)
add_subdirectory(src/gameplay)
# File lắp ráp gốc chỉ include contract của module con trực tiếp (architecture §8 quy tắc 8).
target_link_libraries(ktmbot-worker PRIVATE ktmbot_worker ktmbot_session ktmbot_persistence ktmbot_observability ktmbot_gameplay)
if(BUILD_TESTING)
  # Bộ não chạy trên GameData giả: nhận nhiệm vụ săn quái, đánh, trả, đăng nhập lại kiểm trạng thái.
  add_ktmbot_gameplay_test(s4_brain tests/gameplay/s4_brain.cpp)
  target_link_libraries(ktmbot-s4_brain-test PRIVATE ktmbot_gameplay)
  target_compile_definitions(ktmbot-s4_brain-test PRIVATE KTMBOT_CONFIG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/config")
  add_ktmbot_gameplay_test(gameplay_control_criteria tests/gameplay/control_criteria.cpp)
  target_link_libraries(ktmbot-gameplay_control_criteria-test PRIVATE ktmbot_gameplay)
  target_compile_definitions(ktmbot-gameplay_control_criteria-test PRIVATE KTMBOT_CONFIG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/config")
  # KiemTheMobile#279: xông tới (45016), khinh công (45020) qua WorldProjection, xung 112, Hunter và Mover thật.
  add_ktmbot_gameplay_test(displaced tests/gameplay/displaced_test.cpp)
  target_link_libraries(ktmbot-displaced-test PRIVATE ktmbot_gameplay)
  target_compile_definitions(ktmbot-displaced-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}/config/behavior.default.json")
  # Tiêu chí xong của contract thao tác treo cho worker (KiemTheMobile#250).
  add_executable(ktmbot-reconcile-criteria-test tests/reconcile_criteria_test.cpp)
  target_link_libraries(ktmbot-reconcile-criteria-test PRIVATE ktmbot_worker ktmbot_persistence)
  add_test(NAME reconcile_criteria COMMAND ktmbot-reconcile-criteria-test)
  set_tests_properties(reconcile_criteria PROPERTIES TIMEOUT 90)
  # KiemTheMobile#250: mất kết nối giữa lúc đi rồi bật lại (worker, Store SQLite và Mover thật, kết nối giả).
  add_executable(ktmbot-resume-after-disconnect-test tests/resume_after_disconnect_test.cpp)
  target_link_libraries(ktmbot-resume-after-disconnect-test PRIVATE ktmbot_worker ktmbot_persistence ktmbot_gameplay)
  target_compile_definitions(ktmbot-resume-after-disconnect-test PRIVATE
    KTMBOT_BEHAVIOR_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/config/behavior.schema.json"
    KTMBOT_BEHAVIOR_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}/config/behavior.default.json")
  add_test(NAME resume_after_disconnect COMMAND ktmbot-resume-after-disconnect-test)
  set_tests_properties(resume_after_disconnect PROPERTIES TIMEOUT 120)
  # Lớp bọc bộ não trong file lắp ráp gốc phải chuyển tiếp mọi hàm của Brain (KiemTheMobile#250). Test nạp thẳng worker_app.cpp.
  add_executable(ktmbot-scoped-brain-test tests/scoped_brain_test.cpp)
  target_compile_features(ktmbot-scoped-brain-test PRIVATE cxx_std_20)
  target_link_libraries(ktmbot-scoped-brain-test PRIVATE ktmcore::ktmcore PkgConfig::CURL_PC OpenSSL::Crypto ZLIB::ZLIB
    SQLite::SQLite3 Threads::Threads ktmbot_viewer ktmbot_lib_gametypes ktmbot_worker ktmbot_session ktmbot_persistence
    ktmbot_observability ktmbot_gameplay)
  add_test(NAME scoped_brain COMMAND ktmbot-scoped-brain-test)
  # Tiêu chí của contract giữ lease khi worker bị đứng (KiemTheMobile#261).
  add_executable(ktmbot-lease-stall-criteria-test tests/lease_stall_criteria_test.cpp)
  target_link_libraries(ktmbot-lease-stall-criteria-test PRIVATE ktmbot_worker ktmbot_persistence)
  add_test(NAME lease_stall_criteria COMMAND ktmbot-lease-stall-criteria-test)
  set_tests_properties(lease_stall_criteria PROPERTIES TIMEOUT 120)
  # Tiêu chí của contract kho bận (KiemTheMobile#275), chạy ở mọi lần build.
  add_executable(ktmbot-store-busy-criteria-test tests/store_busy_criteria_test.cpp)
  target_link_libraries(ktmbot-store-busy-criteria-test PRIVATE ktmbot_worker ktmbot_persistence SQLite::SQLite3 Threads::Threads)
  add_test(NAME store_busy_criteria COMMAND ktmbot-store-busy-criteria-test)
  set_tests_properties(store_busy_criteria PROPERTIES TIMEOUT 300)
  # Kho bận qua đúng lắp ráp thật của run_worker. Test nạp thẳng worker_app.cpp.
  add_executable(ktmbot-worker-app-busy-test tests/worker_app_busy_test.cpp)
  target_compile_features(ktmbot-worker-app-busy-test PRIVATE cxx_std_20)
  target_compile_definitions(ktmbot-worker-app-busy-test PRIVATE KTMBOT_CONFIG_DIR="${CMAKE_CURRENT_SOURCE_DIR}/config")
  target_link_libraries(ktmbot-worker-app-busy-test PRIVATE ktmcore::ktmcore PkgConfig::CURL_PC OpenSSL::Crypto ZLIB::ZLIB
    SQLite::SQLite3 Threads::Threads ktmbot_viewer ktmbot_lib_gametypes ktmbot_worker ktmbot_session ktmbot_persistence
    ktmbot_observability ktmbot_gameplay)
  add_test(NAME worker_app_busy COMMAND ktmbot-worker-app-busy-test)
  set_tests_properties(worker_app_busy PROPERTIES TIMEOUT 120)
endif()
