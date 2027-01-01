// make_xoyo: hoạt động Tiêu Dao Cốc, độ dễ (KiemTheMobile#387, AGENTS.md mục "Tiêu Dao Cốc"). Bốn đoạn: chờ đủ điều kiện (blocked), lập đội ở phòng
// báo danh (gather, together), bấm NPC (enter), chơi hết lượt (play). Trong lượt server là người đưa đi: mọi 162 được trả lời ở answer, và sang ải mới
// nhận ra bằng 123, không bằng mã map. Luật server viết tắt: S = XoYo_Script_KillMonster.cs, E = XoYo_EventScript.cs.
#include "contract/xoyo.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
namespace {
using ktmcore::serialization::Object;

constexpr std::int64_t kHourMs = 3600000, kDayMs = 24 * kHourMs;
constexpr std::uint64_t kDialogGapMs = 600;     // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms cho mạng như Mover
constexpr std::uint64_t kTellMs = 300000;       // số đo sức đổi liên tục lúc đánh: mỗi chừng này mới chép vào trí nhớ
constexpr std::uint64_t kLeadMs = 10000;        // đòn của đội trưởng cũ hơn chừng này thì không còn nói lên nó đang đánh con nào
constexpr int kRefusalsPerDay = 2;              // NPC từ chối chừng này lần thì thôi tới ngày mai (AGENTS.md)
constexpr std::int64_t kBossKind = 3;           // MonsterData trường 17: trùm

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key, std::int64_t fallback = 0) {
    const auto* n = get<std::int64_t>(row, key);
    return n ? *n : fallback;
}
float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }
// "Tiêu Dao Cốc (Dễ) - ải 3" (E:297): số ở cuối tên. 0 khi không có.
int stage_number(const std::string& title) {
    std::size_t at = title.size();
    while (at > 0 && title[at - 1] >= '0' && title[at - 1] <= '9') --at;
    const auto digits = title.substr(at);
    return digits.empty() || digits.size() > 3 ? 0 : std::stoi(digits);
}

class Xoyo final : public Activity {
    enum class Step { talk, enter, map };
    struct Pending { contracts::ProtocolRequest request; Step step = Step::talk; std::int64_t actor = -1; std::uint64_t serial = 0; };
    struct Menu { std::int64_t id = 0, actor = -1; std::string text; std::set<std::int64_t> choices; std::uint64_t serial = 0; };
    // Gói 162 chưa có 123 trả về. sent: đã trả lời.
    struct Transfer { Object fields; int map = 0; bool sent = false; std::uint64_t at = 0; };
    struct Stage {
        int n = 0, map = 0;
        bool passed = false, down = false;
        std::map<std::size_t, double> fit;          // dòng <Map> cùng mã map → mức khớp với quái đã thấy
        std::set<std::int64_t> seen, dead_bosses;
    };
    struct Run { Stage stage; bool in_stage = false; int passed = 0; std::optional<XoyoTeam> team; };
    struct Outing {
        bool gathering = false, formed = false, declined = false, led = false, handed = false;
        std::uint64_t until = 0, steady_since = 0, hand_since = 0, wait_until = 0;
        std::int64_t leader = 0;
        std::set<std::int64_t> members;
    };

    const std::string id_ = "xoyo";
    XoyoPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::XoyoDef> def_;
    std::string bad_data_;
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::string reason_, skipped_;
    std::uint64_t next_ = 0, reviewed_at_ = 0, sequence_ = 0, clicked_at_ = 0;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    std::uint64_t serial_ = 0, answered_ = 0;
    std::optional<Transfer> transfer_;
    std::optional<Run> run_;
    Outing outing_;
    bool counted_ = false;                          // lượt này đã ghi vào day_
    std::optional<std::uint64_t> skip_until_;       // giờ hẹn đã thôi (mốc hết giờ gom)
    std::optional<std::pair<std::int64_t, std::uint64_t>> lead_hit_;   // con đội trưởng vừa đánh, lúc nào
    int target_ = 0;                                // mã quái đang giao Hunter
    // Giờ máy chủ theo gói nhịp tim gần nhất (SCClientHeart thẻ 3), và lúc nhận nó.
    std::int64_t server_ms_ = 0;
    std::uint64_t server_at_ = 0;
    // ----- Trí nhớ -----
    std::int64_t day_ = -1;                         // ngày máy chủ của today_; -1: chưa có gói nhịp tim nào
    XoyoDay today_;
    int refusals_ = 0;
    double told_ = 0;                               // sức đo gần nhất để nhớ
    std::optional<std::uint64_t> told_at_;
    std::optional<XoyoTeam> lost_;
    std::string keys_;                              // các khóa xoyo_* lúc thua

    // ----- Đọc config, server -----
    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    [[nodiscard]] static std::string keys_of(const contracts::BehaviorConfig& c) {
        std::ostringstream out;
        for (const auto& k : c.schema().keys) {
            if (!k.key.starts_with("xoyo_")) continue;
            out << k.key << '=';
            if (k.type == contracts::BehaviorType::choice) out << c.choice(k.key);
            else if (k.type == contracts::BehaviorType::boolean) out << c.flag(k.key);
            else if (k.type == contracts::BehaviorType::integer) out << c.integer(k.key);
            out << ';';
        }
        return out.str();
    }
    [[nodiscard]] SecondRound second_round() const {
        const auto& v = config_->choice("xoyo_second_round");
        return v == "always" ? SecondRound::always : v == "never" ? SecondRound::never : SecondRound::rewarded;
    }
    [[nodiscard]] double rate() const { const auto fresh = ports_.hunter.boss_rate(); return fresh > 0 ? fresh : told_; }
    [[nodiscard]] std::optional<std::uint64_t> meeting_until(std::uint64_t now) const {
        const auto until = xoyo_meeting(now, ms("xoyo_party_every_ms"), ms("xoyo_party_offset_ms"), ms("xoyo_party_wait_ms"));
        return until && until != skip_until_ ? until : std::nullopt;
    }
    [[nodiscard]] bool open_now(std::uint64_t now) const {
        const auto hour = int((server_ms_ + std::int64_t(now - server_at_)) % kDayMs / kHourMs);
        return std::any_of(def_->open_hours.begin(), def_->open_hours.end(), [&](const auto& h) { return hour >= h.first && hour < h.second; });
    }
    [[nodiscard]] bool is_stage(int map) const {
        return def_ && std::any_of(def_->maps.begin(), def_->maps.end(), [&](const auto& s) { return s.map == map; });
    }
    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }

    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi"). Không gồm giờ hẹn. today: chỉ xét hôm nay còn đi được nữa không, bỏ qua
    // những thứ chờ là hết (giờ mở, đang ở đội khác).
    [[nodiscard]] std::string blocked(const GameIo& io, bool today = false) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!bad_data_.empty()) return bad_data_;
        if (day_ < 0) return "chờ giờ máy chủ";
        const int level = int(role(io, 5));
        if (level < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (!today && io.view.server_state->team.id() >= 0 && !ports_.squad.view(io).in_team) return "đang ở đội khác";
        if (!xoyo_round_left(*def_, kXoyoEasy, today_, second_round()))
            return today_.rounds >= def_->rounds_per_day ? "hết lượt hôm nay" : "lượt nữa hôm nay không còn uy danh (xoyo_second_round)";
        if (refusals_ >= kRefusalsPerDay) return "NPC báo danh đã từ chối " + std::to_string(kRefusalsPerDay) + " lần hôm nay";
        if (!today && !open_now(io.now_ms)) return "ngoài giờ báo danh";
        if (rate() <= 0) return "chưa đo được sức đánh trùm";
        const int percent = int(config_->integer("xoyo_min_pass_percent"));
        if (!xoyo_people(*def_, kXoyoEasy, level, rate(), percent))
            return "đủ " + std::to_string(kXoyoTeamMax) + " người như mình vẫn không qua nổi " + std::to_string(percent) + "% số ải";
        // Đội 6 người toàn người lạ, cấp chưa biết: chỉ tính đông hơn hoặc mạnh hơn. Đội trưởng xét lại bằng đội thật.
        if (!xoyo_may_retry(lost_, {rate(), 0, std::vector<std::int64_t>(std::size_t(kXoyoTeamMax), 0)}, stronger()))
            return "thua cả lượt ở lần trước, mạnh lên mới đi lại";
        return {};
    }
    [[nodiscard]] int stronger() const { return int(config_->integer("xoyo_stronger_percent")); }

    // ----- Ghi ý định -----
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "xoyo=FAIL reason=" << why << "\n" << std::flush; }
    bool open(GameIo& io, Step step, std::int64_t actor, const std::string& before) {
        static constexpr const char* names[] = {"talk", "enter", "map"};
        const std::string name = names[int(step)];
        const auto& s = io.view.session;
        Pending p{{s, "xoyo." + name, "xoyo-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
                       std::to_string(++sequence_) + "-" + name, io.now_ms + ms("reply_ms"), true}, step, actor, serial_};
        if (!io.start || !io.start(p.request, before)) return false;
        pending_ = std::move(p);
        return true;
    }
    bool close(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt) {
        const auto p = *std::exchange(pending_, std::nullopt);
        const bool known = phase != contracts::RequestPhase::indeterminate;
        if (finish && finish({p.request, phase, known, known}, p.request.session, receipt, false)) return true;
        fail("nhật ký không nhận kết quả");
        return false;
    }

    // ----- Đổi map do server (162 → 123) -----
    void see_forced(const Object& row, const GameIo& io) {
        const auto map = int(number(row, 3));
        // Ngoài lượt chỉ nhận lần đưa vào ải: đi NPC, qua cổng, hồi sinh có Mover và Sống sót trả lời.
        if (!run_ && !is_stage(map)) return;
        transfer_ = Transfer{row, map, false, io.now_ms};
    }
    // Trả lời 162 ngay trong nhịp này. nullopt: không có gì phải trả lời.
    std::optional<TickResult> answer(GameIo& io) {
        if (!transfer_) return {};
        if (transfer_->sent) {
            if (pending_ && pending_->step == Step::map && io.now_ms >= pending_->request.deadline_monotonic_ms) {
                std::cout << "xoyo=MAP-SILENT to=" << transfer_->map << "\n" << std::flush;
                if (!close(io.finish, contracts::RequestPhase::rejected, "server state after reply_ms: map=" + std::to_string(here(io)))) return TickResult::failed;
                transfer_.reset();
                return {};
            }
            // Không ghi được ý định thì vẫn phải thôi chờ đúng hạn.
            if (!pending_ && io.now_ms >= transfer_->at + ms("reply_ms")) { transfer_.reset(); return {}; }
            return TickResult::working;
        }
        if (!io.view.server_state->transition.waiting()) { transfer_.reset(); return {}; }   // đã có người trả lời
        if (!io.budget.can_dispatch(io.view)) return TickResult::working;
        if (pending_) {
            // Được đưa vào ải chính là câu trả lời của lần bấm vào; hội thoại đang mở thì không còn nghĩa.
            const bool entered = pending_->step == Step::enter;
            if (!close(io.finish, entered ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected,
                       "server moves role to map=" + std::to_string(transfer_->map))) return TickResult::failed;
        }
        auto body = ktmcore::serialization::encode_message(io.schema, "scmap_change", transfer_->fields);
        if (!body) { fail("thiếu layout scmap_change"); return TickResult::failed; }
        if (hunting_) ports_.hunter.stop();
        // Cả đội vắng 10 giây là mất ải, nên không chờ ý định của Hunter đóng xong: nhật ký chưa nhận thì vẫn trả lời.
        const bool noted = open(io, Step::map, -1, "from=" + std::to_string(here(io)) + ";to=" + std::to_string(transfer_->map));
        if (!io.send(123, *body)) {
            if (noted && !close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay")) return TickResult::failed;
            return TickResult::working;   // chưa gửi được: nhịp sau trả lời lại, server vẫn đang chờ
        }
        transfer_->sent = true;
        transfer_->at = io.now_ms;
        return TickResult::working;
    }
    // 123: server đã đặt nhân vật ở map mới, hoặc từ chối. Xét cả khi người đang lái trả lời thay bot.
    void see_reply(const ktmcore::session::MapReply& reply, const GameIo& io) {
        if (reply.transfer) {
            if (pending_ && pending_->step == Step::map)
                (void)close(io.finish, contracts::RequestPhase::confirmed, "server map=" + std::to_string(here(io)));
            transfer_.reset();
            arrived(io);
        } else if (transfer_ && transfer_->sent) {
            std::cout << "xoyo=MAP-REFUSED to=" << transfer_->map << "\n" << std::flush;
            if (pending_ && pending_->step == Step::map) (void)close(io.finish, contracts::RequestPhase::rejected, "server refused map change");
            transfer_.reset();
        }
    }
    void arrived(const GameIo& io) {
        const int map = here(io);
        menu_.reset();
        lead_hit_.reset();
        target_ = 0;
        if (is_stage(map)) {
            if (!run_) begin(io, true);
            const int n = run_->stage.n + 1;
            run_->stage = Stage{};
            run_->stage.n = n;
            run_->stage.map = map;
            run_->in_stage = true;
            std::cout << "xoyo=STAGE n=" << n << " map=" << map << "\n" << std::flush;
        } else if (run_ && map == def_->waiting_map) {
            run_->in_stage = false;
        } else if (run_) finish_run(io);
    }

    // ----- Một lượt -----
    void begin(const GameIo& io, bool count) {
        run_.emplace();
        const auto squad = ports_.squad.view(io);
        if (squad.in_team) run_->team = team_of(squad);
        if (count && !counted_) ++today_.rounds;
        counted_ = false;
        outing_.gathering = false;
        std::cout << "xoyo=ENTER round=" << today_.rounds << " size=" << squad.members.size() << "\n" << std::flush;
    }
    void finish_run(const GameIo& io) {
        const auto run = *std::exchange(run_, std::nullopt);
        std::cout << "xoyo=END passed=" << run.passed << " round=" << today_.rounds << "\n" << std::flush;
        if (run.passed > 0) lost_.reset();
        else if (run.team) {
            lost_ = run.team;
            keys_ = keys_of(*config_);
            std::cout << "xoyo=LOSE size=" << lost_->members.size() << " rate=" << std::llround(lost_->rate) << " levels=" << lost_->levels << "\n" << std::flush;
        }
        drop(io.now_ms);
    }
    // Đang ở trong ải mà hoạt động chưa biết (bộ não dựng lại sau khi người trả nhân vật): chơi nốt. Lượt này đã đếm lúc vào.
    void resume(const GameIo& io) {
        const int map = here(io);
        if (run_ || transfer_ || (!is_stage(map) && map != def_->waiting_map)) return;
        begin(io, false);
        run_->stage.map = is_stage(map) ? map : 0;
        run_->stage.n = 1;                          // 50061 kế tiếp nói đúng số
        run_->in_stage = is_stage(map);
    }
    void see_board(const Object& row) {
        const auto* title = get<std::string>(row, 1);
        const int n = title && run_ ? stage_number(*title) : 0;
        if (n > 0 && n <= def_->stages) run_->stage.n = n;
    }
    // Dòng <Map> khớp nhất với quái đã thấy; hai dòng cùng mã map khác nhau ở chỗ quái đứng.
    [[nodiscard]] const contracts::XoyoStage* layout() const {
        const contracts::XoyoStage* best = nullptr;
        double top = -1;
        for (std::size_t i = 0; i < def_->maps.size(); ++i) {
            const auto& s = def_->maps[i];
            if (s.map != run_->stage.map || s.difficulty != kXoyoEasy) continue;
            const auto it = run_->stage.fit.find(i);
            const double fit = it == run_->stage.fit.end() ? 0 : it->second;
            if (fit > top) { top = fit; best = &s; }
        }
        return best;
    }
    void see_monster(std::int64_t actor, const ktmcore::state::Entity& mob) {
        auto& stage = run_->stage;
        const bool boss = mob.number(17) == kBossKind;
        if (boss && mob.number(9) <= 0) stage.dead_bosses.insert(actor);
        if (!stage.seen.insert(actor).second) return;
        const contracts::Point at{int(mob.number(6)), int(mob.number(7))};
        for (std::size_t i = 0; i < def_->maps.size(); ++i) {
            const auto& s = def_->maps[i];
            if (s.map != stage.map || s.difficulty != kXoyoEasy) continue;
            double fit = 0;
            for (const auto& foe : s.foes) if (foe.monster == mob.number(11)) fit = std::max(fit, 1 / (1 + double(apart(foe.at, at)) / 100));
            stage.fit[i] += fit;
        }
    }
    // Quái đang thấy, đòn của đội trưởng, trùm chết. Gọi ở mỗi gói vì xác quái có thể mất trước nhịp kế.
    void watch(const ktmcore::session::WorldEvent& ev, const GameIo& io) {
        auto& stage = run_->stage;
        const auto& world = *io.view.server_state;
        if (!run_->in_stage || here(io) != stage.map) return;
        const bool alive = role(io, 16) > 0;
        if (!alive && !stage.down) { stage.down = true; std::cout << "xoyo=DOWN n=" << stage.n << "\n" << std::flush; }
        for (const auto& [actor, mob] : world.population.monsters) if (mob) see_monster(actor, *mob);
        const auto leader = world.team.leader();
        for (const auto& row : ev.combat.hits) {
            if (!row.monster) continue;
            if (row.hit.source == leader) lead_hit_ = {row.hit.target, io.now_ms};
            const auto it = world.population.monsters.find(row.hit.target);
            if (row.hit.hp <= 0 && it != world.population.monsters.end() && it->second && it->second->number(17) == kBossKind)
                stage.dead_bosses.insert(row.hit.target);
        }
        const auto* plan = layout();
        if (stage.down || stage.passed || !plan) return;   // đã ngã thì ải này không tính nữa, kể cả khi vừa sống lại mà chưa được đưa đi
        const auto bosses = std::size_t(std::count_if(plan->foes.begin(), plan->foes.end(), [](const auto& f) { return f.boss; }));
        if (!bosses || stage.dead_bosses.size() < bosses) return;   // S:397-416: trùm cuối chết là xong ải
        stage.passed = true;
        ++run_->passed;
        ++today_.passed;
        std::cout << "xoyo=PASS n=" << stage.n << " today=" << today_.passed << "\n" << std::flush;
    }
    // Con sẽ đánh: đội trưởng đang đánh con nào thì đánh con đó, không thì quái thường gần nhất, hết quái thường thì trùm.
    TickResult play(GameIo& io) {
        const auto& stage = run_->stage;
        const auto where = "ải " + std::to_string(stage.n) + "/" + std::to_string(def_->stages);
        if (!run_->in_stage || here(io) != stage.map) {
            reason_ = "chờ ở khu chờ, ải " + std::to_string(stage.n);
            return rest(io);
        }
        if (role(io, 16) <= 0) { reason_ = "đã ngã ở " + where; return rest(io); }
        if (stage.passed) { reason_ = "đã qua " + where + ", chờ ải sau"; return rest(io); }
        const auto* plan = layout();
        if (!plan || plan->foes.empty()) { reason_ = where + ": không có dữ liệu ải ở map " + std::to_string(stage.map); return rest(io); }
        reason_ = where + ", map " + std::to_string(stage.map);
        const auto& monsters = io.view.server_state->population.monsters;
        const auto me = position(io);
        const auto code_of = [&](std::int64_t actor) {
            const auto it = monsters.find(actor);
            return it != monsters.end() && it->second && it->second->number(9) > 0 ? int(it->second->number(11)) : 0;
        };
        const auto known = [&](int code) { return std::any_of(plan->foes.begin(), plan->foes.end(), [&](const auto& f) { return f.monster == code; }); };
        int code = 0;
        std::int64_t actor = 0;
        const auto squad = ports_.squad.view(io);
        if (!squad.leader && lead_hit_ && io.now_ms - lead_hit_->second < kLeadMs && known(code_of(lead_hit_->first))) {
            actor = lead_hit_->first;
            code = code_of(actor);
        }
        if (!code) {
            bool boss = true, kept = false;
            float best = 0;
            for (const auto& [id, mob] : monsters) {
                const int c = mob ? code_of(id) : 0;
                if (!c || !known(c)) continue;
                const bool big = mob->number(17) == kBossKind;
                if (!big && c == target_) kept = true;   // còn con cùng loại thì đánh tiếp loại đó, không đổi qua đổi lại
                const float away = apart(me, {int(mob->number(6)), int(mob->number(7))});
                if (code && (big != boss ? big : away >= best)) continue;
                code = c; best = away; boss = big;
            }
            if (kept) code = target_;
        }
        if (!code) code = known(target_) ? target_ : plan->foes.front().monster;   // chưa thấy con nào: Hunter đi xem các chỗ quái đứng
        HuntGoal goal{stage.map, code, 0, 0, 0, "xoyo", true};
        goal.actor = actor;
        goal.party = std::max(1, int(std::count_if(squad.members.begin(), squad.members.end(), [&](const auto& m) { return m.map == stage.map && m.hp > 0; })));
        for (const auto& f : plan->foes) goal.areas.push_back({f.at, 0, 1});
        if (!ports_.hunter.hunt(goal)) {
            if (!ports_.hunter.status().busy) { reason_ = where + ": " + ports_.hunter.status().reason; ports_.hunter.stop(); return TickResult::idle; }
        } else target_ = code;
        hunting_ = true;
        return drive_hunter(io);
    }
    TickResult drive_hunter(GameIo& io) {
        if (ports_.hunter.tick(io) == TickResult::failed) { fail("hunt: " + ports_.hunter.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    // Đứng yên; đòn đang chờ server thì làm nốt.
    TickResult rest(GameIo& io) {
        if (!hunting_) return TickResult::idle;
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        return hunting_ ? drive_hunter(io) : TickResult::idle;
    }

    // ----- Lập đội -----
    [[nodiscard]] XoyoTeam team_of(const SquadView& squad) const {
        XoyoTeam t{rate(), 0, {}};
        for (const auto& m : squad.members) { t.levels += m.level; t.members.push_back(m.role); }
        return t;
    }
    [[nodiscard]] int percent_of(const SquadView& squad) const {
        int top = 0;
        for (const auto& m : squad.members) top = std::max(top, m.level);
        return xoyo_pass_percent(*def_, kXoyoEasy, top, rate() * double(squad.members.size()));
    }
    void drop(std::uint64_t now) {
        ports_.squad.leave();
        outing_ = {};
        const auto until = xoyo_meeting(now, ms("xoyo_party_every_ms"), ms("xoyo_party_offset_ms"), ms("xoyo_party_wait_ms"));
        if (until) skip_until_ = until;
    }
    TickResult disband(std::uint64_t now, const std::string& why) {
        std::cout << "xoyo=DISBAND reason=" << why << " size=" << outing_.members.size() << "\n" << std::flush;
        drop(now);
        reason_ = "thôi chuyến này: " + why;
        return TickResult::idle;
    }
    [[nodiscard]] std::optional<contracts::NpcSpot> npc() const {
        for (const auto& s : data_->npcs(def_->register_npc)) if (s.map == def_->register_map) return s;
        return {};
    }
    // Đi tới NPC báo danh, cũng là chỗ hẹn; nullopt là đang đứng đó.
    std::optional<TickResult> go_meeting(GameIo& io) {
        const auto spot = npc();
        if (!spot) return disband(io.now_ms, "không có chỗ đứng của NPC báo danh");
        if (here(io) == spot->map && apart(position(io), spot->at) <= tolerance()) return {};
        if (!ports_.mover.go({spot->map, spot->at, 0, "xoyo meet"})) return disband(io.now_ms, "không tới được phòng báo danh: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult gather(GameIo& io, std::uint64_t until) {
        const auto now = io.now_ms;
        if (!outing_.gathering) {
            outing_ = {};
            outing_.gathering = true;
            outing_.until = until;
            const int level = int(role(io, 5)), most = kXoyoTeamMax;
            std::cout << "xoyo=SEEK percent=" << xoyo_pass_percent(*def_, kXoyoEasy, level, rate() * most) << " people="
                      << xoyo_people(*def_, kXoyoEasy, level, rate(), int(config_->integer("xoyo_min_pass_percent")))
                      << " rate=" << std::llround(rate()) << " until=" << until << "\n" << std::flush;
        }
        reason_ = "đang lập đội ở phòng báo danh";
        if (auto r = go_meeting(io)) return *r;
        SquadGoal goal{here(io), position(io), def_->min_level, INT_MAX, 2, outing_.until, "xoyo"};
        goal.title = "Tiêu Dao Cốc";
        if (server_ms_) goal.leave_server_ms = server_ms_ + std::int64_t(outing_.until - server_at_);
        if (!ports_.squad.gather(goal)) return disband(now, "không gom được đội: " + ports_.squad.status().reason);
        (void)ports_.squad.tick(io);
        say_squad();
        return TickResult::working;
    }
    // Đã rao lúc nào, còn mấy chỗ, hoặc đang chờ gì: hiện trên dashboard.
    void say_squad() {
        reason_ = "đang lập đội ở phòng báo danh";
        if (const auto note = ports_.squad.status().reason; !note.empty()) reason_ += "; " + note;
    }
    [[nodiscard]] static std::int64_t leader_of(const GameIo& io, const SquadView& squad) {
        return squad.leader ? io.view.session.role_id : io.view.server_state->team.leader();
    }
    TickResult together(GameIo& io, const SquadView& squad) {
        const auto now = io.now_ms;
        std::set<std::int64_t> members;
        for (const auto& m : squad.members) members.insert(m.role);
        const auto lead = leader_of(io, squad);
        if (members != outing_.members || lead != outing_.leader) {
            if (lead != outing_.leader) outing_.handed = false;
            outing_.members = std::move(members);
            outing_.leader = lead;
            outing_.steady_since = now;
        }
        if (!outing_.formed) {
            if (!squad.complete) {
                if (now >= outing_.until) return disband(now, "not-enough-people");
                if (auto r = go_meeting(io)) return *r;
                (void)ports_.squad.tick(io);
                say_squad();
                return TickResult::working;
            }
            outing_.formed = true;
            outing_.wait_until = now + ms("xoyo_party_wait_ms");
            std::cout << "xoyo=SQUAD size=" << squad.members.size() << " leader=" << int(squad.leader) << " levels=";
            for (std::size_t i = 0; i < squad.members.size(); ++i) std::cout << (i ? "," : "") << squad.members[i].level;
            std::cout << " percent=" << percent_of(squad) << "\n" << std::flush;
        }
        if (squad.members.size() < 2) return disband(now, "too-few");
        if (now >= outing_.wait_until) return disband(now, "nobody-starts");
        if (auto r = go_meeting(io)) return *r;
        if (!squad.leader) { outing_.led = false; reason_ = "chờ đội trưởng báo danh"; return TickResult::idle; }
        if (percent_of(squad) < config_->integer("xoyo_min_pass_percent") || !xoyo_may_retry(lost_, team_of(squad), stronger())) return hand_over(io, squad);
        if (now < outing_.steady_since + ms("reply_ms")) { reason_ = "đội vừa đổi người, chờ chắc không ai rời"; return TickResult::idle; }
        if (!std::all_of(squad.members.begin(), squad.members.end(), [&](const auto& m) { return m.map == here(io); })) {
            reason_ = "chờ đồng đội tới phòng báo danh";
            return TickResult::idle;
        }
        return enter(io);
    }
    // Đội trưởng thấy đội yếu so với sức mình: nhường người kế. Quay lại mình lần nữa là không ai nhận dẫn.
    TickResult hand_over(GameIo& io, const SquadView& squad) {
        const auto now = io.now_ms, me = std::uint64_t(io.view.session.role_id);
        if (outing_.declined && !outing_.led) return disband(now, "nobody-leads");
        if (!outing_.led) outing_.hand_since = now;
        outing_.declined = outing_.led = true;
        const auto* map = data_->map(here(io));
        if (!map || !map->team.change_leader || now - outing_.hand_since >= 2 * ms("reply_ms")) return disband(now, "cannot-hand-over");
        reason_ = "đội chưa đủ sức, nhường đội trưởng";
        if (!outing_.handed) {
            std::int64_t next = 0, least = 0;
            for (const auto& m : squad.members) {
                if (std::uint64_t(m.role) == me) continue;
                if (std::uint64_t(m.role) > me && (!next || m.role < next)) next = m.role;
                if (!least || m.role < least) least = m.role;
            }
            const auto to = next ? next : least;
            if (ports_.squad.promote(to)) {
                outing_.handed = true;
                std::cout << "xoyo=HANDOVER to=" << to << "\n" << std::flush;
            }
        }
        (void)ports_.squad.tick(io);
        return TickResult::working;
    }

    // ----- Bấm NPC -----
    TickResult enter(GameIo& io) {
        const auto now = io.now_ms;
        const auto spot = npc();
        std::int64_t actor = -1;
        for (const auto& [id, who] : io.view.server_state->population.residents)
            if (who && who->number(2) == def_->register_npc && spot && apart({int(who->number(5)), int(who->number(6))}, spot->at) <= tolerance()) actor = id;
        if (actor < 0) { reason_ = "chờ thấy NPC báo danh"; return TickResult::idle; }
        if (clicked_at_ && now < clicked_at_ + kDialogGapMs) return TickResult::working;
        const auto before = "npc=" + std::to_string(def_->register_npc) + ";map=" + std::to_string(here(io));
        if (!menu_ || menu_->actor != actor || menu_->serial <= answered_) {
            if (!open(io, Step::talk, actor, before)) return TickResult::idle;   // nhật ký còn việc khác: nhịp sau thử lại
            clicked_at_ = now;
            if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::talk, actor}, io.send) != ktmcore::session::ActionResult::sent)
                return close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? TickResult::idle : TickResult::failed;
            return TickResult::working;
        }
        answered_ = menu_->serial;
        // Server gửi và nhận lựa chọn của script Lua bằng số âm (Lua_NPCDialog.AddSelection), dữ liệu của bot giữ số trong script.
        const auto choice = -std::int64_t(def_->selections.at(kXoyoEasy));
        if (!menu_->choices.contains(choice)) return refused(io, menu_->text);
        auto packet = io.view.server_state->dialog_reply(io.schema, {menu_->id, actor, {}}, choice, -1);
        if (!packet) return refused(io, "không dựng được gói trả lời hội thoại");
        if (!open(io, Step::enter, actor, before + ";choice=" + std::to_string(choice) + ";rounds=" + std::to_string(today_.rounds))) return TickResult::idle;
        ++today_.rounds;                            // ghi trước khi gửi: tắt bot giữa chừng không quên lượt này
        counted_ = true;
        clicked_at_ = now;
        if (!io.send(packet->command, packet->body)) {
            uncount();
            return close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? TickResult::idle : TickResult::failed;
        }
        return TickResult::working;
    }
    void uncount() { if (std::exchange(counted_, false)) --today_.rounds; }
    // NPC trả lời câu khác thay vì đưa vào: bỏ giờ hẹn này.
    TickResult refused(GameIo& io, const std::string& text) {
        uncount();
        ++refusals_;
        std::cout << "xoyo=REFUSED text=" << text << "\n" << std::flush;
        return disband(io.now_ms, "refused");
    }
    TickResult tick_pending(GameIo& io) {
        const auto& p = *pending_;
        const bool answered = menu_ && menu_->serial > p.serial && menu_->actor == p.actor, late = io.now_ms >= p.request.deadline_monotonic_ms;
        if (!answered && !late) return TickResult::working;
        const bool asked = p.step == Step::enter;
        const auto receipt = answered ? "server dialog=" + std::to_string(menu_->id) : "server state after reply_ms: map=" + std::to_string(here(io));
        // Lựa chọn được làm thì server đưa đi (answer), không mở hội thoại.
        if (!close(io.finish, answered && !asked ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected, receipt)) return TickResult::failed;
        if (asked) { const auto text = answered ? menu_->text : std::string("NPC không trả lời"); if (answered) answered_ = menu_->serial; return refused(io, text); }
        return answered ? TickResult::working : disband(io.now_ms, "NPC báo danh không mở hội thoại");
    }

    // ----- Gói server -----
    void heart(const ktmcore::serialization::Frame& frame, std::uint64_t now) {
        const auto fields = ktmcore::serialization::decode_fields(frame.body);
        const auto at = fields ? ktmcore::state::Entity(*fields).number(3) : 0;
        if (at <= 0) return;
        server_ms_ = at;
        server_at_ = now;
        new_day(at / kDayMs);
    }
    void new_day(std::int64_t day) {
        if (day_ >= 0 && day != day_) { today_ = {}; refusals_ = 0; }
        day_ = day;
    }
    void read_menu(const Object& row) {
        Menu m;
        m.id = number(row, 1);
        m.actor = number(row, 2);
        if (const auto* text = get<std::string>(row, 3)) m.text = *text;
        if (const auto* options = get<Object>(row, 4)) for (const auto& [key, label] : *options) m.choices.insert(key);
        m.serial = ++serial_;
        menu_ = std::move(m);
    }

public:
    Xoyo(std::shared_ptr<const contracts::GameData> data, XoyoPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->xoyo();
        if (!def_) bad_data_ = "config server không có XoYo.xml";
        else if (def_->register_npc <= 0 || !def_->selections.contains(kXoyoEasy) || !npc()) bad_data_ = "không đọc được NPC báo danh";
        else if (def_->open_hours.empty()) bad_data_ = "không đọc được giờ báo danh";
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config);
        if (!config_) return;
        const auto now = keys_of(*config_);
        if (lost_ && now != keys_) lost_.reset();
        keys_ = now;
        skip_until_.reset();
    }
    void set_active(bool active) override { active_ = active; }
    // Trong lượt là đang săn, để Sống sót ăn và uống như lúc làm nhiệm vụ.
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_ || !run_->in_stage) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    // KiemTheMobile#388: món do quái ở các ải bot qua được rơi ra.
    [[nodiscard]] std::string gives(int item, const GameIo& io) const override {
        if (!run_ && !blocked(io, true).empty()) return {};
        if (!def_) return {};
        const auto from = data_->droppers(item);
        return std::any_of(def_->maps.begin(), def_->maps.end(), [&](const auto& s) {
            return s.difficulty == kXoyoEasy && s.kill_only && std::any_of(s.foes.begin(), s.foes.end(), [&](const auto& f) { return std::binary_search(from.begin(), from.end(), f.monster); });
        }) ? "Tiêu Dao Cốc" : "";
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (failed_ || !config_) return false;
        if (run_ || transfer_) return true;
        return blocked(io).empty() && (outing_.gathering || outing_.formed || meeting_until(io.now_ms));
    }
    // Tắt hoạt động thì không hẹn ai: bộ não hỏi cả hoạt động không được xếp hạng. Lượt đang chơi thì chơi nốt.
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io) && (run_ || transfer_ || config_->flag("activity_xoyo")); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || transfer_ || pending_ || moving_ || (hunting_ && ports_.hunter.status().busy) || ports_.squad.status().busy ||
                             (!active_ && (outing_.gathering || outing_.formed))), reason_};   // bị thôi giữa lúc lập đội: còn phải rời đội
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        if (auto r = answer(io)) return *r;
        if (pending_) return tick_pending(io);
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) {
            if (moving_) { ports_.mover.cancel(); moving_ = false; }
            if (hunting_ && ports_.hunter.status().busy) return drive_hunter(io);
            return play(io);
        }
        if (hunting_) return rest(io);
        if (moving_) return drive_mover(io);
        if (ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        const auto squad = ports_.squad.view(io);
        if (!active_ || role(io, 16) <= 0) {
            if (active_) { reason_ = "đang ngã"; return TickResult::idle; }
            if (outing_.gathering || outing_.formed) return disband(io.now_ms, "switched-off");
            return TickResult::idle;
        }
        if (auto why = blocked(io); !why.empty()) {
            if (outing_.gathering || outing_.formed) (void)disband(io.now_ms, why);
            reason_ = std::move(why);
            return TickResult::idle;
        }
        if (squad.gave_seat && (outing_.gathering || outing_.formed)) {
            (void)disband(io.now_ms, "gave-seat");
            reason_ = "đã nhường chỗ cho người chơi xin vào, thôi chuyến này";
            return TickResult::idle;
        }
        if (squad.in_team && !outing_.gathering && !outing_.formed) { reason_ = "chờ rời đội cũ"; (void)ports_.squad.tick(io); return TickResult::idle; }
        if (squad.in_team) return together(io, squad);
        if (outing_.formed) return disband(io.now_ms, "team-gone");
        const auto until = meeting_until(io.now_ms);
        if (outing_.gathering && io.now_ms >= outing_.until) return disband(io.now_ms, "not-enough-people");
        if (!until) { reason_ = "chờ giờ hẹn"; return TickResult::idle; }
        return gather(io, *until);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!bad_data_.empty() || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (frame.command == 23) heart(frame, now);
        if (frame.command == 50005 && ev.dialog_row) read_menu(*ev.dialog_row);
        if (frame.command == 162 && ev.forced) see_forced(*ev.forced, io);
        if (frame.command == 123 && ev.map_reply) see_reply(*ev.map_reply, io);
        else if (!run_ && !transfer_ && io.view.fresh_for(io.view.session)) resume(io);
        if (frame.command == 50061 && ev.activity.board) see_board(*ev.activity.board);
        if (run_) watch(ev, io);
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0 && (!told_at_ || now - *told_at_ >= kTellMs)) { told_ = std::round(fresh); told_at_ = now; }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn.
        if (run_ || now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_xoyo")) return;
        const auto why = blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            std::cout << "xoyo=SKIP reason=" << (why.empty() ? "chờ giờ hẹn" : why) << "\n" << std::flush;   // hết bị chặn cũng ghi, để dashboard không giữ lý do cũ
        }
        if (!why.empty()) reason_ = why;
        else if (!outing_.gathering && !outing_.formed && !meeting_until(now)) reason_ = "chờ giờ hẹn";
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "xoyo lost receipt; no replay");
        // Rớt mạng giữa lượt: vào lại là ở ngoài, lượt đó đã dùng (AllowReconnect = false, E:290).
        run_.reset(); transfer_.reset(); menu_.reset(); outing_ = {};
        moving_ = hunting_ = counted_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (day_ < 0 && told_ <= 0 && !lost_) return {};
        std::ostringstream out;
        out.precision(17);
        out << 1 << ' ' << day_ << ' ' << today_.rounds << ' ' << today_.passed << ' ' << refusals_ << ' ' << told_ << ' ' << (lost_ ? 1 : 0);
        if (lost_) {
            out << ' ' << keys_ << ' ' << lost_->rate << ' ' << lost_->levels << ' ' << lost_->members.size();
            for (const auto role : lost_->members) out << ' ' << role;
        }
        out << " .";
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, refusals = 0, has = 0;
        std::int64_t day = -1;
        XoyoDay today;
        double told = 0;
        std::optional<XoyoTeam> lost;
        std::string keys, end, more;
        if (!(in >> version) || version != 1 || !(in >> day >> today.rounds >> today.passed >> refusals >> told >> has)) return false;
        if (has) {
            std::size_t n = 0;
            lost.emplace();
            if (!(in >> keys >> lost->rate >> lost->levels >> n) || n > std::size_t(kXoyoTeamMax)) return false;
            for (; n; --n) { std::int64_t role = 0; if (!(in >> role)) return false; lost->members.push_back(role); }
        }
        if (!(in >> end) || end != "." || in >> more || today.rounds < 0 || today.passed < 0) return false;
        const auto now = day_;
        day_ = day; today_ = today; refusals_ = refusals; told_ = told;
        if (now >= 0) new_day(now);                 // gói nhịp tim đã tới trước lúc đọc được
        lost_ = lost && keys == keys_ ? lost : std::nullopt;
        std::cout << "xoyo=RECALL rounds=" << today_.rounds << " passed=" << today_.passed << " rate=" << std::llround(told_) << " lost=" << int(lost_.has_value()) << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_xoyo(std::shared_ptr<const ktmbot::contracts::GameData> data, XoyoPorts ports) {
    return std::make_unique<Xoyo>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
