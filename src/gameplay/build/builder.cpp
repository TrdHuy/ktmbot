// make_builder: phát triển nhân vật theo contract B3 (AGENTS.md của module).
// - Vào phái: chọn phái hợp giới tính bằng pick, dùng dịch vụ đọc từ Lua của server (vật phẩm trước, NPC sau),
//   trả lời hội thoại đúng lựa chọn Lua (AddSelection(id) lên dây là -id), xác nhận bằng 50003 hoặc role phiên mới.
// - Cộng tiềm năng (516) theo potential_mode khi server báo điểm còn lại (50001).
// - Cộng kỹ năng (45001) theo build_skill_order khi role có điểm kỹ năng và danh sách kỹ năng (45000).
// Mọi lựa chọn (phái, nhánh, cách vào phái, cách cộng điểm, nhịp) đọc từ config hành vi ở mỗi quyết định
// (config/README.md). Mọi gói dựng bằng ktmcore (Outgoing, PlayAction, World::dialog_reply); không có bảng phái, NPC
// hay vật phẩm viết tay.
#include "contract/build.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <set>

namespace ktmbot::gameplay::build {
namespace c = ktmbot::contracts;
namespace s = ktmcore::serialization;

std::vector<int> eligible_factions(const c::GameData& data, int sex, const std::vector<int>& bag_items) {
    const auto services = data.services(c::NpcServiceKind::join_faction);
    auto usable = [&](const c::NpcService& svc) {
        if (svc.kind != c::NpcServiceKind::join_faction) return false;
        if (svc.item > 0) return std::find(bag_items.begin(), bag_items.end(), svc.item) != bag_items.end();
        return svc.npc > 0 && data.map(svc.map) != nullptr;
    };
    std::vector<int> out;
    for (const auto& f : data.factions()) {
        if (f.id <= 0 || (f.sex_limit != -1 && f.sex_limit != sex)) continue;
        const bool open = std::any_of(services.begin(), services.end(), [&](const c::NpcService& svc) {
            return (svc.faction == f.id || (svc.faction == 0 && svc.faction_selection_base > 0)) && usable(svc);
        });
        if (open) out.push_back(f.id);
    }
    return out;
}

std::array<int, 4> split_potential(const c::FactionRoute& route, int remaining) {
    std::array<int, 4> out{};
    std::int64_t sum = 0;
    for (int w : route.potential_weights) sum += std::max(w, 0);
    if (sum <= 0 || remaining <= 0) return out;
    std::array<std::int64_t, 4> frac{};
    std::int64_t given = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::int64_t n = std::int64_t(remaining) * std::max(route.potential_weights[i], 0);
        out[i] = int(n / sum);
        frac[i] = n % sum;
        given += out[i];
    }
    std::array<std::size_t, 4> order{0, 1, 2, 3};
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return frac[a] > frac[b]; });
    for (std::size_t k = 0; given < remaining && k < 4; ++k, ++given) ++out[order[k]];
    return out;
}

std::vector<std::pair<int, int>> plan_skill_points(const c::GameData& data, const c::FactionRoute& route, int level,
                                                   int points, const std::map<int, int>& current) {
    std::vector<std::pair<int, int>> out;
    for (int id : route.skills) {
        if (points <= 0) break;
        const auto* def = data.skill(id);
        auto it = current.find(id);
        if (!def || it == current.end()) continue;
        const int cap = std::min(def->max_level, level - def->require_level + 1);
        if (cap <= it->second) continue;
        const int add = std::min(cap - it->second, points);
        out.emplace_back(id, add);
        points -= add;
    }
    return out;
}

// Bảng kỹ năng (KiemTheMobile#340).
std::vector<std::pair<int, int>> plan_wanted_points(const c::GameData& data, const c::FactionRoute& route, int level, int points,
                                                    const std::map<int, int>& current,
                                                    const std::vector<std::pair<int, int>>& wanted) {
    std::vector<std::pair<int, int>> out;
    c::FactionRoute rest = route;   // chiêu không ai chỉ định
    for (const auto& [id, target] : wanted) {
        const auto left = std::find(rest.skills.begin(), rest.skills.end(), id);
        if (left == rest.skills.end()) continue;   // không thuộc nhánh, hoặc mã lặp
        std::erase(rest.skills, id);
        const auto* def = data.skill(id);
        const auto now = current.find(id);
        if (!def || now == current.end()) continue;
        const int add = std::min(std::min({target, def->max_level, level - def->require_level + 1}) - now->second, points);
        if (add <= 0) continue;
        out.emplace_back(id, add);
        points -= add;
    }
    const auto more = plan_skill_points(data, rest, level, points, current);
    out.insert(out.end(), more.begin(), more.end());
    return out;
}

// Thiên Võ Đường (KiemTheMobile#517).
std::vector<FactionPick> rank_picks(const std::vector<c::FactionDef>& factions, const std::vector<FactionPick>& among, const PickRule& rule, const Pick& pick) {
    std::vector<int> order;
    for (const auto& p : among) if (std::find(order.begin(), order.end(), p.faction) == order.end()) order.push_back(p.faction);
    if (order.empty()) return {};
    auto first = std::find(order.begin(), order.end(), rule.faction);
    if (first == order.end()) first = order.begin() + std::ptrdiff_t(std::min(pick(order.size()), order.size() - 1));
    std::rotate(order.begin(), first, order.end());
    std::vector<FactionPick> out;
    for (const int id : order) {
        const auto has = [&](int route) { return std::find(among.begin(), among.end(), FactionPick{id, route}) != among.end(); };
        int lead = has(rule.branch) ? rule.branch : 0;
        if (const auto def = std::find_if(factions.begin(), factions.end(), [&](const auto& f) { return f.id == id; }); !lead && def != factions.end() && !def->routes.empty()) {
            for (const auto& r : def->routes) if (!lead && has(r.id) && (rule.branch_auto == "physical" ? r.physical : rule.branch_auto == "magic" && !r.physical)) lead = r.id;
            if (!lead) lead = def->routes[std::size_t(std::max<std::int64_t>(rule.role, 0)) % def->routes.size()].id;
        }
        if (has(lead)) out.push_back({id, lead});
        for (const auto& p : among) if (p.faction == id && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    }
    return out;
}

namespace {
const s::Value* field(const s::Object& row, int tag) {
    for (const auto& [k, v] : row) if (k == tag) return &v;
    return nullptr;
}
std::optional<std::int64_t> number(const s::Object& row, int tag) {
    if (const auto* v = field(row, tag)) if (const auto* n = std::get_if<std::int64_t>(&v->data)) return *n;
    return {};
}
std::string text(const s::Object& row, int tag) {
    if (const auto* v = field(row, tag)) if (const auto* t = std::get_if<std::string>(&v->data)) return *t;
    return {};
}

// Server không mở hội thoại khi NPC xa hơn 400 đơn vị (KT_TCPHandler_NPCAndItem.cs:99).
constexpr double npc_reach = 400;

// Hàng trong túi như KPlayerGoods.GetFreeBagSpaces: Site 0, GCount > 0, Using < 0.
bool in_bag(const s::Object& row) {
    return number(row, 7).value_or(0) == 0 && number(row, 9).value_or(0) > 0 && number(row, 3).value_or(0) < 0;
}

// Hộp thoại server vừa mở (50005 NPC, 50030 vật phẩm), giữ để chọn đúng lựa chọn và làm lý do khi bị từ chối.
struct Menu {
    ktmcore::protocol::DialogIdentity identity{};
    std::set<std::int64_t> choices;
    std::string text;
    std::uint64_t serial = 0;
};

class FactionBuilder final : public Builder {
    enum class Stage { route, moving, open, dialog, confirm };
    struct Join {
        FactionGoal goal;
        int faction = 0;
        std::string label;
        Stage stage = Stage::route;
        c::NpcService service;
        bool chosen = false;
        std::vector<std::int64_t> choices;   // giá trị lên dây (-AddSelection)
        std::size_t next = 0;
        std::int64_t actor = -1;
        std::uint64_t answered = 0, last_send = 0, deadline = 0, retry = 0;
        unsigned misses = 0;                 // số lần liên tiếp server im lặng
        std::optional<c::ProtocolRequest> request;
    };
    struct Pending {
        c::ProtocolRequest request;
        std::int64_t level = 0, before = 0, spent = 0;
        std::vector<std::pair<int, int>> skills;
        std::map<int, int> skill_before;
        std::uint64_t serial = 0;
    };

    Ports ports_;
    std::shared_ptr<const c::GameData> data_;
    std::vector<c::FactionDef> factions_;   // GameData chỉ đọc: nạp một lần
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const c::BehaviorConfig> config_;
    std::string data_error_;
    std::mt19937_64 rng_{std::random_device{}()};
    bool own_pick_ = false;                   // người gọi không đưa nguồn chọn
    static std::size_t pick_for(std::int64_t role, std::size_t n) {
        std::uint64_t x = std::uint64_t(role) + 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL; x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL; x ^= x >> 31;
        return std::size_t(x % n);
    }

    // Quan sát của phiên hiện tại.
    c::SessionIdentity session_{};
    bool seen_ = false;
    int faction_ = 0, sex_ = -1, level_ = 0;
    std::int64_t role_ = 0;
    std::vector<int> bag_items_;
    std::optional<Menu> menu_;
    std::uint64_t serial_ = 0;
    std::uint64_t spend_after_ = 0; // nhật ký từ chối (con khác đang có ý định dở): thử lại sau decision_ms
    std::uint64_t dialog_at_ = 0;   // 50005/50030 gần nhất chưa có 50033; quá reply_ms coi như đã đóng
    std::optional<std::int64_t> remaining_;   // 50001 trường 1 của RoleAttributes
    std::int64_t remaining_level_ = 0;
    std::uint64_t remaining_serial_ = 0, next_query_ = 0;
    std::optional<bool> allocated_;
    std::uint64_t skills_serial_ = 0;

    std::optional<Join> join_;
    bool join_failed_ = false;
    int branch_goal_ = 0;
    std::optional<Pending> potential_, skill_;
    std::int64_t potential_blocked_ = -1, skill_blocked_ = -1;
    std::uint64_t sequence_ = 0;
    std::string reason_;

    std::uint64_t decision_ms() const { return std::uint64_t(config_->integer("decision_ms")); }
    std::uint64_t reply_ms() const { return std::uint64_t(config_->integer("reply_ms")); }
    // Lỗi khiến Builder không chạy được: thiếu GameData hoặc chưa nhận config.
    std::string blocked() const {
        if (!data_error_.empty()) return data_error_;
        if (!config_) return "chưa nhận config hành vi (set_behavior_config)";
        return {};
    }
    // build_join_via: item_then_npc, npc_only, item_only.
    bool use_items() const { return ports_.clicks && config_->choice("build_join_via") != "npc_only"; }
    bool use_npcs() const { return config_->choice("build_join_via") != "item_only"; }
    // Nhánh chỉ định: FactionGoal::branch của người gọi, không có thì build_branch.
    int wanted_branch() const { return branch_goal_ > 0 ? branch_goal_ : int(config_->integer("build_branch")); }
    // Điểm tiềm năng theo potential_mode: weights dùng trọng số nhánh; single dồn vào một ô (route_main là ô có trọng
    // số lớn nhất, bằng nhau thì ô đứng trước); manual dùng bốn potential_manual_*. Cùng cách chia, làm tròn của
    // split_potential (thứ tự Sức mạnh, Thân pháp, Ngoại công, Nội công).
    std::array<int, 4> potential_split(const c::FactionRoute& r, int remaining) const {
        const auto& mode = config_->choice("potential_mode");
        if (mode == "weights") return split_potential(r, remaining);
        c::FactionRoute shaped = r;
        if (mode == "manual") {
            shaped.potential_weights = {int(config_->integer("potential_manual_strength")),
                                        int(config_->integer("potential_manual_dexterity")),
                                        int(config_->integer("potential_manual_stamina")),
                                        int(config_->integer("potential_manual_energy"))};
            return split_potential(shaped, remaining);
        }
        const auto& one = config_->choice("potential_single");
        static constexpr const char* names[] = {"strength", "dexterity", "stamina", "energy"};
        std::size_t at = 0;
        if (one == "route_main") {
            for (std::size_t i = 1; i < 4; ++i) if (r.potential_weights[i] > r.potential_weights[at]) at = i;
        } else {
            for (std::size_t i = 0; i < 4; ++i) if (one == names[i]) at = i;
        }
        shaped.potential_weights = {};
        shaped.potential_weights[at] = 1;
        return split_potential(shaped, remaining);
    }
    // Kỹ năng theo build_skill_order: route_order giữ thứ tự Faction.xml; highest_level_first xếp RequireLevel cao
    // trước; attack_first xếp kỹ năng gây sát thương (IsDamageSkill) trước. Xếp ổn định rồi plan_skill_points.
    // skill_points khác rỗng (#340): cộng cho chiêu người quản lý chỉ định trước, không vượt cấp đã đặt.
    std::vector<std::pair<int, int>> skill_plan(const c::FactionRoute& r, int points, const std::map<int, int>& current) const {
        const auto& order = config_->choice("build_skill_order");
        std::vector<std::pair<int, int>> wanted;
        for (const auto& text : config_->list("skill_points")) {   // "mã:cấp", dạng đã kiểm theo schema
            int id = 0, target = 0;
            const char* end = text.data() + text.size();
            const auto colon = std::from_chars(text.data(), end, id).ptr;
            if (colon != end && std::from_chars(colon + 1, end, target).ec == std::errc{}) wanted.emplace_back(id, target);
        }
        if (order == "route_order") return plan_wanted_points(*data_, r, level_, points, current, wanted);
        c::FactionRoute shaped = r;
        auto rank = [&](int id) {
            const auto* d = data_->skill(id);
            if (!d) return 0;
            return order == "highest_level_first" ? -d->require_level : (d->damage ? 0 : 1);
        };
        std::stable_sort(shaped.skills.begin(), shaped.skills.end(), [&](int a, int b) { return rank(a) < rank(b); });
        return plan_wanted_points(*data_, shaped, level_, points, current, wanted);
    }

    static bool same_role(const c::SessionIdentity& a, const c::SessionIdentity& b) {
        return a.bot_id == b.bot_id && a.world_id == b.world_id && a.role_id == b.role_id && a.lease_epoch == b.lease_epoch;
    }
    void say(std::string why) {
        if (why != reason_) {
            std::cout << "build=" << why << "\n" << std::flush;
            reason_ = std::move(why);
        }
    }
    std::string intent(const GameIo& io, const char* op) {
        return "build-" + std::to_string(io.view.session.lease_epoch) + "-" +
               std::to_string(io.view.session.connection_generation) + "-" + std::to_string(++sequence_) + "-" + op;
    }
    const c::FactionDef* faction_def(int id) const {
        for (const auto& f : factions_) if (f.id == id) return &f;
        return nullptr;
    }
    std::string faction_name(int id) const {
        const auto* f = faction_def(id);
        return f && !f->name.empty() ? f->name : "phái " + std::to_string(id);
    }

    // ---- Quan sát từ World ----
    void bind(const GameIo& io) {
        if (!io.view.fresh_for(io.view.session)) return;
        if (!seen_ || !c::same_authority(session_, io.view.session)) {
            session_ = io.view.session;
            seen_ = true;
            menu_.reset();
            dialog_at_ = 0;
            remaining_.reset();
            allocated_.reset();
            next_query_ = 0;
        }
        const auto& world = *io.view.server_state;
        const auto& role = world.character.role;
        role_ = role.number(1);
        faction_ = io.view.joined_faction();
        sex_ = int(role.number(3));
        level_ = int(role.number(5));
        bag_items_.clear();
        for (const auto& row : world.goods.storage.rows(0))
            if (in_bag(row)) {
                const int id = int(number(row, 2).value_or(0));
                if (id > 0 && std::find(bag_items_.begin(), bag_items_.end(), id) == bag_items_.end()) bag_items_.push_back(id);
            }
    }
    static int free_slots(const ktmcore::session::World& world) {
        int used = 0;
        for (const auto& row : world.goods.storage.rows(0)) if (in_bag(row)) ++used;
        return int(world.character.role.number(25)) - used;
    }
    static std::map<int, int> skill_levels(const ktmcore::session::World& world, bool* present = nullptr) {
        std::map<int, int> out;
        const auto* raw = field(world.character.role.fields, 28);
        const auto* list = raw ? std::get_if<s::List>(&raw->data) : nullptr;
        if (present) *present = list != nullptr;
        if (!list) return out;
        for (const auto& v : *list)
            if (const auto* row = std::get_if<s::Object>(&v.data)) {
                const auto id = number(*row, 2).value_or(0);
                // Cấp đã học: cấp server báo gồm cả số cấp đang mượn (trường 9, KiemTheMobile#517).
                if (id > 0 && id <= INT32_MAX) out[int(id)] = int(std::max<std::int64_t>(number(*row, 3).value_or(0) - number(*row, 9).value_or(0), 0));
            }
        return out;
    }

    // ---- Nhánh ----
    const c::FactionRoute* route(const ktmcore::session::World* world) const {
        const auto* f = faction_def(faction_);
        if (!f || f->routes.empty()) return nullptr;
        // Nhánh server đã ghi (RoleData.SubID, trường 45) đi trước mọi lựa chọn: cộng điểm nhánh khác bị ngắt kết nối.
        if (world)
            if (const int current = int(world->character.role.number(45)); current > 0)
                for (const auto& r : f->routes) if (r.id == current) return &r;
        if (const int wanted = wanted_branch(); wanted > 0) {
            for (const auto& r : f->routes) if (r.id == wanted) return &r;
            return nullptr;
        }
        if (world) {
            std::set<int> owners;
            for (const auto& [id, level] : skill_levels(*world)) {
                if (level <= 0) continue;
                std::vector<int> in;
                for (const auto& r : f->routes)
                    if (std::find(r.skills.begin(), r.skills.end(), id) != r.skills.end()) in.push_back(r.id);
                if (in.size() == 1) owners.insert(in.front());
            }
            if (owners.size() == 1)
                for (const auto& r : f->routes) if (r.id == *owners.begin()) return &r;
        }
        // build_branch_auto: physical/magic là nhánh đầu tiên đúng loại; không có loại đó hoặc role_id thì theo mã
        // nhân vật (mỗi bot một nhánh, ổn định qua các lần khởi động).
        const auto& by = config_->choice("build_branch_auto");
        for (const auto& r : f->routes)
            if ((by == "physical" && r.physical) || (by == "magic" && !r.physical)) return &r;
        const auto by_role = std::uint64_t(std::max<std::int64_t>(role_, 0)) % f->routes.size();
        return &f->routes[std::size_t(by_role)];
    }
    static std::string route_label(const c::FactionRoute& r) {
        return "nhánh " + (r.name.empty() ? std::to_string(r.id) : r.name) + (r.physical ? " (ngoại công)" : " (nội công)");
    }

    // ---- Vào phái ----
    TickResult fail_join(const GameIo* io, const c::FinishIntent* finish, std::string why, c::RequestPhase phase,
                         bool observed) {
        if (join_ && join_->request && finish && *finish)
            (void)(*finish)({*join_->request, phase, observed, false},
                            io ? io->view.session : join_->request->session, why, false);
        join_.reset();
        join_failed_ = true;
        std::cout << "build-faction=FAIL reason=" << why << "\n" << std::flush;
        reason_ = "vào phái thất bại: " + why;
        return TickResult::failed;
    }
    // Hết giờ mà phiên còn sống (KiemTheMobile#283): server vẫn báo chưa có phái nên đóng rejected bằng chính trạng thái đó, rồi
    // làm lại từ bấm NPC. Lần đầu làm lại ở nhịp quyết định kế tiếp, vẫn im lặng thì mỗi lần nghỉ thêm một reply_ms. Kết quả tới
    // muộn: 50003 đặt phái, tick_join xong ngay; server không cho vào phái lần hai.
    TickResult retry_join(GameIo& io, const std::string& why) {
        auto& j = *join_;
        if (!io.finish || !io.finish({*j.request, c::RequestPhase::rejected, true, true}, io.view.session,
                                     "server state after reply_ms: faction=0;" + why, false))
            return fail_join(&io, nullptr, "nhật ký từ chối đóng ý định vào phái", c::RequestPhase::not_sent, false);
        j.request.reset();
        j.stage = Stage::route;
        j.retry = io.now_ms + decision_ms() + j.misses++ * reply_ms();
        std::cout << "build-faction=TIMEOUT reason=" << why << "\n" << std::flush;
        say(j.label + ": " + why + ", làm lại");
        return TickResult::working;
    }
    bool pick_service(Join& j, const ktmcore::session::World& world) {
        const auto services = data_->services(c::NpcServiceKind::join_faction);
        auto fits = [&](const c::NpcService& svc) {
            return svc.kind == c::NpcServiceKind::join_faction && svc.min_level <= level_ &&
                   (svc.faction == j.faction || (svc.faction == 0 && svc.faction_selection_base > 0));
        };
        // build_join_via: vật phẩm trong túi trước (không phải đi), rồi NPC; hoặc chỉ một trong hai.
        if (use_items())
            for (const auto& svc : services)
                if (fits(svc) && svc.item > 0 &&
                    std::find(bag_items_.begin(), bag_items_.end(), svc.item) != bag_items_.end()) {
                    j.service = svc;
                    j.chosen = true;
                    break;
                }
        if (!j.chosen && use_npcs()) {
            const int map = int(world.character.role.number(12));
            std::optional<c::NpcService> first;
            for (const auto& svc : services) {
                if (!fits(svc) || svc.item > 0 || svc.npc <= 0 || !data_->map(svc.map)) continue;
                if (svc.map == map) { first = svc; break; }
                if (!first) first = svc;
            }
            if (!first) return false;
            j.service = *first;
            j.chosen = true;
        }
        j.choices.clear();
        for (int sel : j.service.selections) j.choices.push_back(-std::int64_t(sel));
        if (j.service.faction == 0) j.choices.push_back(-std::int64_t(j.service.faction_selection_base + j.faction));
        return !j.choices.empty();
    }
    std::optional<c::NpcSpot> spot(const Join& j, const ktmcore::session::World& world) const {
        const auto& role = world.character.role;
        const int map = int(role.number(12));
        const double x = double(role.number(13)), y = double(role.number(14));
        std::optional<c::NpcSpot> best;
        double best_d = std::numeric_limits<double>::max();
        // Mọi dịch vụ NPC cùng phái: ưu tiên NPC ở map hiện tại, gần nhất.
        for (const auto& svc : data_->services(c::NpcServiceKind::join_faction)) {
            if (svc.item > 0 || svc.npc != j.service.npc || svc.faction != j.service.faction) continue;
            for (const auto& n : data_->npcs(svc.npc)) {
                if (n.map != svc.map) continue;
                const double d = n.map == map ? std::hypot(n.at.x - x, n.at.y - y) : 1e12;
                if (d < best_d) { best_d = d; best = n; }
            }
        }
        return best;
    }
    std::int64_t visible_actor(const Join& j, const ktmcore::session::World& world) const {
        const auto& role = world.character.role;
        const double x = double(role.number(13)), y = double(role.number(14));
        std::int64_t actor = -1;
        double best = npc_reach;
        for (const auto& [id, npc] : world.population.residents) {
            if (!npc || npc->number(2) != j.service.npc) continue;
            const double d = std::hypot(double(npc->number(5)) - x, double(npc->number(6)) - y);
            if (d < best) { best = d; actor = id; }
        }
        return actor;
    }

    TickResult tick_join(GameIo& io) {
        auto& j = *join_;
        const auto& world = *io.view.server_state;
        const auto now = io.now_ms;
        // Xác nhận trong phiên: 50003 của đúng role (ktmcore chỉ ghi trường 4 khi id là role).
        if (faction_ != 0) {
            if (j.request && io.finish)
                (void)io.finish({*j.request, c::RequestPhase::confirmed, true, true}, io.view.session,
                                "server faction=" + std::to_string(faction_) + ";50003", false);
            const auto* r = route(&world);
            std::cout << "build-faction=PASS faction=" << faction_ << " role=" << role_
                      << " route=" << (r ? r->id : 0) << "\n" << std::flush;
            reason_ = "đã vào " + faction_name(faction_) + (r ? ", " + route_label(*r) : "");
            join_.reset();
            return TickResult::done;
        }
        // Mover còn ý định dở (vd. chặng cổng đang chờ 123): để Mover xong trước.
        // Bỏ qua thì ý định đó treo trong nhật ký và mọi gói sau bị từ chối.
        if (j.stage != Stage::moving && ports_.mover.status().busy) {
            const auto r = ports_.mover.tick(io);
            if (r == TickResult::failed) {
                say(j.label + ": di chuyển hỏng: " + ports_.mover.status().reason);
                return TickResult::idle;
            }
            if (ports_.mover.status().busy) return TickResult::working;
        }
        switch (j.stage) {
        case Stage::route: {
            if (now < j.retry) return TickResult::idle;
            if (!j.chosen && !pick_service(j, world))
                return fail_join(&io, &io.finish, "không còn dịch vụ vào " + faction_name(j.faction) + " dùng được",
                                 c::RequestPhase::not_sent, false);
            if (j.service.item > 0) { j.stage = Stage::open; return tick_join(io); }
            auto target = spot(j, world);
            if (!target)
                return fail_join(&io, &io.finish, "không có vị trí NPC " + std::to_string(j.service.npc) + " ở map " +
                                 std::to_string(j.service.map), c::RequestPhase::not_sent, false);
            const auto& role = world.character.role;
            if (int(role.number(12)) == target->map &&
                std::hypot(target->at.x - double(role.number(13)), target->at.y - double(role.number(14))) < npc_reach) {
                j.stage = Stage::open;
                return tick_join(io);
            }
            if (!ports_.mover.go({target->map, target->at, 0, "vào phái npc=" + std::to_string(target->npc)})) {
                say(j.label + ": chưa đi tới được NPC " + std::to_string(target->npc) + " ở map " + std::to_string(target->map));
                j.retry = now + decision_ms();
                return TickResult::idle;
            }
            j.stage = Stage::moving;
            [[fallthrough]];
        }
        case Stage::moving: {
            const auto r = ports_.mover.tick(io);
            if (r == TickResult::failed) {
                say(j.label + ": di chuyển hỏng: " + ports_.mover.status().reason);
                j.stage = Stage::route;
                j.retry = now + decision_ms();
                return TickResult::idle;
            }
            if (ports_.mover.status().busy) return TickResult::working;
            // Mover dừng mà chưa tới: ghi lý do (như quest), không lặp im lặng.
            if (!ports_.mover.arrived() && !ports_.mover.status().reason.empty())
                say(j.label + ": chưa tới NPC: " + ports_.mover.status().reason);
            j.stage = Stage::route;
            j.retry = now + decision_ms();
            return TickResult::working;
        }
        case Stage::open: {
            const int free = free_slots(world);
            if (j.service.free_slots > 0 && free < j.service.free_slots) {
                say(j.label + ": túi cần " + std::to_string(j.service.free_slots) + " ô trống (đang trống " +
                    std::to_string(std::max(free, 0)) + ")");
                return TickResult::idle;
            }
            if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) {
                say(j.label + ": chờ quyền gửi gói");
                return TickResult::idle;
            }
            std::optional<s::Frame> packet;
            std::string before = "faction=" + std::to_string(j.faction) + ";script=" + std::to_string(j.service.script) +
                                 ";free=" + std::to_string(free);
            if (j.service.item > 0) {
                if (!ports_.clicks->ready(now)) { say(j.label + ": chờ nhịp click vật phẩm"); return TickResult::idle; }
                std::int64_t db = 0;
                for (const auto& row : world.goods.storage.rows(0))
                    if (in_bag(row) && number(row, 2).value_or(0) == j.service.item) { db = number(row, 1).value_or(0); break; }
                if (db <= 0) {
                    j.chosen = false;
                    j.stage = Stage::route;
                    return TickResult::idle;
                }
                io.receiver.world.items.insert(j.service.item);   // để ktmcore nhận hộp thoại 50030 của vật phẩm này
                packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.use({db});
                if (!packet) return fail_join(&io, nullptr, "ktmcore không dựng được gói dùng vật phẩm", c::RequestPhase::not_sent, false);
                before += ";item=" + std::to_string(j.service.item) + ";db=" + std::to_string(db);
            } else {
                j.actor = visible_actor(j, world);
                if (j.actor < 0) {
                    say(j.label + ": chờ thấy NPC " + std::to_string(j.service.npc) + " trong 400 đơn vị");
                    return TickResult::idle;
                }
                before += ";npc=" + std::to_string(j.service.npc) + ";actor=" + std::to_string(j.actor);
            }
            const c::ProtocolRequest request{io.view.session, "build.join_faction", intent(io, "join-faction"),
                                             now + reply_ms() * (j.choices.size() + 2), true};
            // Kho bận thì start ném (#275): chỉ ghi nhận ý định đang chờ sau khi nhật ký đã nhận.
            if (!io.start(request, before))
                return fail_join(&io, nullptr, "nhật ký từ chối ý định vào phái", c::RequestPhase::not_sent, false);
            j.request = request;
            bool ok = false;
            if (packet) {
                ok = io.send(packet->command, packet->body);
                if (ok) ports_.clicks->note(now);
            } else {
                ok = ktmcore::session::perform(io.receiver, io.schema,
                                               {ktmcore::session::PlayAction::Kind::talk, j.actor}, io.send) ==
                     ktmcore::session::ActionResult::sent;
            }
            if (!ok) return fail_join(&io, &io.finish, "gửi gói mở hội thoại hỏng, không gửi lại", c::RequestPhase::indeterminate, false);
            j.answered = serial_;
            j.next = 0;
            j.last_send = now;
            j.deadline = now + reply_ms();
            j.stage = Stage::dialog;
            say(j.label + ": đã " + (packet ? "dùng vật phẩm " + std::to_string(j.service.item)
                                            : "bấm NPC " + std::to_string(j.service.npc)) + ", chờ hộp thoại");
            return TickResult::working;
        }
        case Stage::dialog: {
            const bool fresh = menu_ && menu_->serial > j.answered &&
                (j.service.item > 0 ? (menu_->identity.item && menu_->identity.item->id == j.service.item)
                                    : (!menu_->identity.item && menu_->identity.npc == j.actor));
            if (!fresh) {
                if (now >= j.deadline)
                    return retry_join(io, "server không mở hộp thoại trong " + std::to_string(reply_ms()) + " ms");
                return TickResult::working;
            }
            // Server bỏ qua click hội thoại cách nhau dưới DialogClickDelay; decision_ms >= 500 giữ nhịp đó.
            if (now < j.last_send + decision_ms()) return TickResult::working;
            const auto choice = j.choices[j.next];
            if (!menu_->choices.contains(choice))
                return fail_join(&io, &io.finish, "hộp thoại không có lựa chọn " + std::to_string(-choice) + ": " + menu_->text,
                                 c::RequestPhase::rejected, true);
            const bool last = j.next + 1 == j.choices.size();
            const int free = free_slots(world);
            if (last && j.service.free_slots > 0 && free < j.service.free_slots) {
                say(j.label + ": túi cần " + std::to_string(j.service.free_slots) + " ô trống (đang trống " +
                    std::to_string(std::max(free, 0)) + ")");
                return TickResult::working;
            }
            auto packet = world.dialog_reply(io.schema, menu_->identity, choice, -1);
            if (!packet) return fail_join(&io, &io.finish, "ktmcore từ chối trả lời hộp thoại", c::RequestPhase::indeterminate, false);
            if (!io.send(packet->command, packet->body))
                return fail_join(&io, &io.finish, "gửi trả lời hộp thoại hỏng, không gửi lại", c::RequestPhase::indeterminate, false);
            j.answered = menu_->serial;
            j.last_send = now;
            j.deadline = now + reply_ms();
            if (++j.next == j.choices.size()) j.stage = Stage::confirm;
            return TickResult::working;
        }
        case Stage::confirm:
            if (now < j.deadline) return TickResult::working;
            if (menu_ && menu_->serial > j.answered)
                return fail_join(&io, &io.finish, "server trả hộp thoại, không đổi phái: " + menu_->text,
                                 c::RequestPhase::rejected, true);
            return retry_join(io, "không có 50003 trong " + std::to_string(reply_ms()) + " ms");
        }
        return TickResult::idle;
    }

    // ---- Cộng điểm ----
    bool start_pending(GameIo& io, std::optional<Pending>& slot, Pending p, const char* capability, const char* op,
                       const std::string& before) {
        p.request = {io.view.session, capability, intent(io, op), io.now_ms + reply_ms(), true};
        if (!io.start(p.request, before)) {
            say(std::string(capability) + ": nhật ký từ chối ý định, thử lại sau");
            spend_after_ = io.now_ms + decision_ms();
            return false;
        }
        slot = std::move(p);
        return true;
    }
    void close(GameIo& io, std::optional<Pending>& slot, c::RequestPhase phase, bool ok, const std::string& receipt) {
        if (slot && io.finish) (void)io.finish({slot->request, phase, ok || phase == c::RequestPhase::rejected, ok},
                                               io.view.session, receipt, false);
        slot.reset();
    }
    // Trả true nếu đã gửi một gói ở nhịp này.
    bool tick_potential(GameIo& io, const c::FactionRoute& r) {
        const auto now = io.now_ms;
        if (potential_) {
            auto& p = *potential_;
            if (allocated_ && !*allocated_) {
                potential_blocked_ = p.level;
                close(io, potential_, c::RequestPhase::rejected, false, "server 516 -1");
                say("server từ chối cộng tiềm năng, chờ lên cấp");
            } else if (allocated_ && *allocated_ && remaining_ && remaining_serial_ > p.serial && *remaining_ == p.before - p.spent) {
                close(io, potential_, c::RequestPhase::confirmed, true,
                      "server remaining=" + std::to_string(p.before) + "->" + std::to_string(*remaining_));
                std::cout << "build-potential=PASS role=" << role_ << " spent=" << p.spent << "\n" << std::flush;
            } else if (now >= p.request.deadline_monotonic_ms) {
                potential_blocked_ = p.level;
                close(io, potential_, c::RequestPhase::indeterminate, false, "516 không xác nhận đúng hạn, không gửi lại");
                say("cộng tiềm năng chưa được xác nhận, chờ lên cấp");
            }
            return false;
        }
        if (!remaining_ || remaining_level_ != level_) {
            if (now < next_query_) return false;
            auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.profile("");
            next_query_ = now + reply_ms();
            return packet && io.send(packet->command, packet->body);
        }
        if (*remaining_ <= 0 || potential_blocked_ == level_ || *remaining_ > INT32_MAX) return false;
        const auto split = potential_split(r, int(*remaining_));
        const std::int64_t total = std::int64_t(split[0]) + split[1] + split[2] + split[3];
        if (total <= 0) { say(route_label(r) + ": cách cộng tiềm năng " + config_->choice("potential_mode") + " không chia được điểm"); return false; }
        // split: Sức mạnh, Thân pháp, Ngoại công, Nội công -> CSPropAddPoint: Sức mạnh, Nội công, Thân pháp, Ngoại công.
        auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.allocate(
            {split[0], split[3], split[1], split[2]});
        if (!packet) return false;
        Pending p;
        p.level = level_; p.before = *remaining_; p.spent = total; p.serial = remaining_serial_;
        allocated_.reset();
        if (!start_pending(io, potential_, p, "build.potential", "potential",
                           "remaining=" + std::to_string(*remaining_) + ";str=" + std::to_string(split[0]) +
                           ";dex=" + std::to_string(split[1]) + ";sta=" + std::to_string(split[2]) +
                           ";int=" + std::to_string(split[3])))
            return false;
        if (!io.send(packet->command, packet->body)) {
            potential_blocked_ = level_;
            close(io, potential_, c::RequestPhase::indeterminate, false, "gửi 516 hỏng, không gửi lại");
            return false;
        }
        return true;
    }
    bool tick_skills(GameIo& io, const c::FactionRoute& r) {
        const auto& world = *io.view.server_state;
        if (skill_) {
            auto& p = *skill_;
            if (skills_serial_ > p.serial) {
                const auto now_levels = skill_levels(world);
                bool ok = true;
                for (const auto& [id, add] : p.skills) {
                    auto it = now_levels.find(id);
                    if (it == now_levels.end() || it->second != p.skill_before[id] + add) ok = false;
                }
                if (ok) {
                    close(io, skill_, c::RequestPhase::confirmed, true, "server 45000 skills raised");
                    std::cout << "build-skills=PASS role=" << role_ << " spent=" << p.spent << "\n" << std::flush;
                    return false;
                }
            }
            if (io.now_ms >= p.request.deadline_monotonic_ms) {
                skill_blocked_ = p.level;
                close(io, skill_, c::RequestPhase::indeterminate, false, "45001 không xác nhận đúng hạn, không gửi lại");
                say("cộng kỹ năng chưa được xác nhận, chờ lên cấp");
            }
            return false;
        }
        bool present = false;
        const auto current = skill_levels(world, &present);
        const auto points = world.character.role.number(49);
        if (!present || points <= 0 || skill_blocked_ == level_ || points > INT32_MAX) return false;
        const auto plan = skill_plan(r, int(points), current);
        if (plan.empty()) return false;
        ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::distribute};
        action.id = r.id;
        Pending p;
        p.level = level_; p.before = points; p.serial = skills_serial_; p.skills = plan;
        std::string before = "route=" + std::to_string(r.id) + ";points=" + std::to_string(points);
        for (const auto& [id, add] : plan) {
            action.changes.push_back({id, {std::int64_t{add}}});
            p.skill_before[id] = current.at(id);
            p.spent += add;
            before += ";" + std::to_string(id) + "+" + std::to_string(add);
        }
        if (!start_pending(io, skill_, p, "build.skills", "skills", before)) return false;
        if (ktmcore::session::perform(io.receiver, io.schema, action, io.send) != ktmcore::session::ActionResult::sent) {
            skill_blocked_ = level_;
            close(io, skill_, c::RequestPhase::indeterminate, false, "gửi 45001 hỏng, không gửi lại");
            return false;
        }
        return true;
    }

public:
    FactionBuilder(std::shared_ptr<const c::GameData> data, Ports ports)
        : ports_(std::move(ports)), data_(std::move(data)) {
        if (!data_) data_error_ = "builder cần game data (GameData) đã nạp";
        else factions_ = data_->factions();
        // build_faction = 0: ngẫu nhiên giữa các bot nhưng ổn định cho từng role (băm role_id), để khởi động lại
        // giữa đường không đổi sang phái khác. Chưa biết role thì dùng nguồn ngẫu nhiên.
        own_pick_ = !ports_.pick;
        if (own_pick_) ports_.pick = [this](std::size_t n) {
            return role_ > 0 ? pick_for(role_, n) : std::uniform_int_distribution<std::size_t>(0, n - 1)(rng_);
        };
    }

    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> config) override { config_ = std::move(config); }

    bool join_faction(const FactionGoal& goal) override {
        if (const auto why = blocked(); !why.empty()) { reason_ = why; return false; }
        if (!seen_) { reason_ = "chưa có dữ liệu nhân vật từ server"; return false; }
        if (faction_ != 0) { reason_ = "đã có phái " + faction_name(faction_); return false; }
        if (join_) { reason_ = "đang vào phái: " + join_->label; return false; }
        const auto& factions = factions_;
        auto eligible = eligible_factions(*data_, sex_, use_items() ? bag_items_ : std::vector<int>{});
        // eligible_factions tính cả dịch vụ NPC; build_join_via item_only chỉ giữ phái có vật phẩm vào phái trong túi.
        if (!use_npcs()) std::erase_if(eligible, [&](int id) {
            for (const auto& svc : data_->services(c::NpcServiceKind::join_faction))
                if (svc.item > 0 && (svc.faction == id || (svc.faction == 0 && svc.faction_selection_base > 0)) &&
                    std::find(bag_items_.begin(), bag_items_.end(), svc.item) != bag_items_.end()) return false;
            return true;
        });
        const std::string sex = sex_ == 0 ? "nam" : sex_ == 1 ? "nữ" : "giới tính " + std::to_string(sex_);
        if (eligible.empty()) {
            reason_ = "không có phái hợp " + sex + " có dịch vụ vào phái (đã xét " + std::to_string(factions.size()) + " phái)";
            return false;
        }
        Join j;
        j.goal = goal;
        // Phái chỉ định: FactionGoal::faction của người gọi, không có thì build_faction; 0 là chọn ngẫu nhiên.
        const int wanted = goal.faction > 0 ? goal.faction : int(config_->integer("build_faction"));
        if (wanted > 0) {
            if (std::find(eligible.begin(), eligible.end(), wanted) == eligible.end()) {
                reason_ = faction_name(wanted) + " không hợp " + sex + " hoặc không có dịch vụ vào phái";
                return false;
            }
            j.faction = wanted;
            j.label = "vào " + faction_name(j.faction) + " (chỉ định)";
        } else {
            const auto n = eligible.size();
            const auto i = std::min(ports_.pick(n), n - 1);
            j.faction = eligible[i];
            j.label = "vào " + faction_name(j.faction) + " (ngẫu nhiên " + std::to_string(i + 1) + "/" + std::to_string(n) + ")";
        }
        branch_goal_ = goal.branch;
        const auto* f = faction_def(j.faction);
        if (f && !f->routes.empty()) {
            const int saved = faction_;
            faction_ = j.faction;
            const auto* r = route(nullptr);
            faction_ = saved;
            if (!r) {
                reason_ = faction_name(j.faction) + " không có nhánh " + std::to_string(wanted_branch());
                return false;
            }
            j.label += ", " + route_label(*r);
        }
        join_ = std::move(j);
        join_failed_ = false;
        reason_ = join_->label;
        std::cout << "build-faction=START " << join_->label << " sex=" << sex_ << " eligible=" << eligible.size() << "\n" << std::flush;
        return true;
    }
    [[nodiscard]] int faction() const override { return faction_; }
    // Trong Thiên Võ Đường Builder không được tick, nên mã nhân vật lấy từ io.
    [[nodiscard]] std::vector<FactionPick> rank(const std::vector<FactionPick>& among, const GameIo& io) const override {
        if (!config_ || !io.view.server_state) return among;
        const auto role = io.view.server_state->character.role.number(1);
        const PickRule rule{int(config_->integer("build_faction")), int(config_->integer("build_branch")), config_->choice("build_branch_auto"), role};
        return rank_picks(factions_, among, rule, own_pick_ ? Pick{[role](std::size_t n) { return pick_for(role, n); }} : ports_.pick);
    }

    TickResult tick(GameIo& io) override {
        bind(io);
        if (const auto why = blocked(); !why.empty()) { reason_ = why; return TickResult::failed; }
        if (!io.view.fresh_for(io.view.session)) return join_ ? TickResult::working : TickResult::idle;
        if (join_) {
            if (join_->request && !c::same_authority(join_->request->session, io.view.session)) {
                // Mỗi phiên một bộ não: phiên đổi là lỗi của bộ não. Không gửi lại, đóng indeterminate rồi dừng vào phái.
                (void)io.finish({*join_->request, c::RequestPhase::indeterminate, false, false},
                                join_->request->session, "phiên đổi giữa lúc vào phái", false);
                return fail_join(&io, nullptr, "phiên đổi giữa lúc vào phái; không gửi lại", c::RequestPhase::not_sent, false);
            }
            return tick_join(io);
        }
        if (join_failed_) return TickResult::failed;
        if (faction_ == 0 || (dialog_at_ && io.now_ms < dialog_at_ + reply_ms())) return TickResult::idle;
        const auto* r = route(io.view.server_state);
        if (!r) {
            if (wanted_branch() > 0) say(faction_name(faction_) + " không có nhánh " + std::to_string(wanted_branch()));
            return TickResult::idle;
        }
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        // Nhật ký chỉ nhận một ý định dở mỗi bot (store.hpp start_gameplay_intent): đang chờ xác nhận cộng kỹ năng thì
        // chỉ đối chiếu nó, không mở cộng tiềm năng, và ngược lại. Ca 175 ngày 24/12/2026 (ktt1995a11, ktt933feb1 vừa
        // vào phái): 50001 về lúc 45001 đang chờ, builder xin ý định build.potential năm lần liền và bị từ chối cả năm.
        if (potential_) (void)tick_potential(io, *r);
        if (skill_) (void)tick_skills(io, *r);
        if (potential_ || skill_) return TickResult::working;
        // Cộng điểm là việc nền: không chen khi Mover đang có việc, và lùi lại khi nhật ký từ chối.
        if (ports_.mover.status().busy || io.now_ms < spend_after_) return TickResult::idle;
        // potential_auto, skill_auto tắt: không cộng mới.
        if (config_->flag("potential_auto") && tick_potential(io, *r)) return TickResult::working;
        if (config_->flag("skill_auto") && tick_skills(io, *r)) return TickResult::working;
        return potential_ || skill_ ? TickResult::working : TickResult::idle;
    }

    // Contract trang-bi-theo-cap (cổng sẵn sàng): cùng điều kiện tick_potential, tick_skills sẽ cộng, hoặc đang chờ xác nhận.
    [[nodiscard]] bool points_pending(const GameIo& io) const override {
        if (potential_ || skill_) return true;
        if (!config_ || faction_ == 0 || !io.view.fresh_for(io.view.session)) return false;
        const auto& world = *io.view.server_state;
        const auto* r = route(&world);
        if (!r) return false;
        const int level = int(world.character.role.number(5));
        if (config_->flag("potential_auto") && potential_blocked_ != level) {
            if (!remaining_ || remaining_level_ != level) return true;   // chưa hỏi 50001 ở cấp này
            if (*remaining_ > 0 && *remaining_ <= INT32_MAX) {
                const auto split = potential_split(*r, int(*remaining_));
                if (std::int64_t(split[0]) + split[1] + split[2] + split[3] > 0) return true;
            }
        }
        if (config_->flag("skill_auto") && skill_blocked_ != level) {
            bool present = false;
            const auto current = skill_levels(world, &present);
            const auto points = world.character.role.number(49);
            if (present && points > 0 && points <= INT32_MAX && !skill_plan(*r, int(points), current).empty()) return true;
        }
        return false;
    }
    void observe(const s::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!io.view.server_state) return;
        const auto cmd = frame.command;
        if (cmd == 50005 || cmd == 50030) {
            dialog_at_ = std::max<std::uint64_t>(io.now_ms, 1);
            if (!ev.dialog_row) return;
            const auto& row = *ev.dialog_row;
            Menu m;
            const bool item = cmd == 50030;
            m.identity.id = number(row, 1).value_or(0);
            if (item) {
                m.identity.npc = 0;
                m.identity.item = ktmcore::protocol::ItemIdentity{number(row, 2).value_or(0), number(row, 3).value_or(0)};
            } else m.identity.npc = number(row, 2).value_or(-1);
            m.text = text(row, item ? 4 : 3);
            if (const auto* v = field(row, item ? 5 : 4))
                if (const auto* choices = std::get_if<s::Object>(&v->data))
                    for (const auto& [key, label] : *choices) m.choices.insert(key);
            m.serial = ++serial_;
            menu_ = std::move(m);
        } else if (cmd == 50033) {
            dialog_at_ = 0;
        } else if (cmd == 50003) {
            faction_ = io.view.joined_faction();
        } else if (cmd == 50001 && ev.profile.row) {
            // RoleAttributes.cs: trường 1 là điểm tiềm năng còn lại.
            if (const auto* v = field(*ev.profile.row, 1))
                if (const auto* attrs = std::get_if<s::Object>(&v->data))
                    if (auto n = number(*attrs, 1); n && *n >= 0) {
                        remaining_ = *n;
                        remaining_level_ = io.view.server_state->character.role.number(5);
                        remaining_serial_ = ++serial_;
                    }
        } else if (cmd == 516 && ev.profile.allocated) {
            allocated_ = *ev.profile.allocated;
        } else if (cmd == 45000) {
            skills_serial_ = ++serial_;
        }
    }

    void interrupted(const c::FinishIntent& finish) override {
        auto close_lost = [&](std::optional<Pending>& slot, std::int64_t& blocked) {
            if (!slot) return;
            if (finish) (void)finish({slot->request, c::RequestPhase::indeterminate, false, false}, slot->request.session,
                                     "mất kết nối khi chờ xác nhận; không gửi lại", false);
            blocked = slot->level;
            slot.reset();
        };
        close_lost(potential_, potential_blocked_);
        close_lost(skill_, skill_blocked_);
        // Phiên kết thúc: bộ não này không có phiên sau. Đóng ý định dở, bỏ việc vào phái.
        if (join_) {
            if (join_->request && finish)
                (void)finish({*join_->request, c::RequestPhase::indeterminate, false, false},
                             join_->request->session, "mất kết nối giữa lúc vào phái; không gửi lại", false);
            reason_ = join_->label + ": phiên kết thúc giữa lúc vào phái";
            join_.reset();
        }
        menu_.reset();
        dialog_at_ = 0;
        remaining_.reset();
        allocated_.reset();
    }

    [[nodiscard]] CapabilityStatus status() const override {
        const bool busy = (join_ && (join_->stage == Stage::dialog || join_->stage == Stage::confirm)) ||
                          potential_.has_value() || skill_.has_value();
        return {busy, reason_};
    }
};
} // namespace

std::unique_ptr<Builder> make_builder(std::shared_ptr<const c::GameData> data, Ports ports) {
    return std::make_unique<FactionBuilder>(std::move(data), std::move(ports));
}
} // namespace ktmbot::gameplay::build
