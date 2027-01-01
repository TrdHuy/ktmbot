// make_military_camp: hoạt động Quân doanh (KiemTheMobile#396, AGENTS.md mục "Quân doanh"). Ba đoạn: chờ đủ điều kiện (blocked), lập đội ở chỗ Trịnh Bát Cô
// (gather, together), làm nhiệm vụ từng tầng theo bảng tiến độ của server (play). Bấm NPC, đổi map, hồi sinh ở server_trip.hpp; bấm cơ quan ở scene_touch.hpp.
#include "contract/military_camp.hpp"
#include "scene_touch.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <climits>
#include <deque>
#include <sstream>

namespace ktmbot::gameplay::activities {
using contracts::CampEvent;
using contracts::CampTask;
using contracts::CampTaskKind;
using contracts::MilitaryCampDef;

namespace {
constexpr std::uint64_t kTeamMapMs = 15000;     // vừa vào phó bản chừng này thì chưa tin map trong bảng đội
constexpr std::uint64_t kHourMs = 3600000;
constexpr float kSight = 300;                   // đứng cách một chỗ chừng này là chắc chắn thấy vật ở đó
constexpr float kGuard = 350;                   // quái sống trong chừng này quanh chỗ sắp bấm thì hạ trước
constexpr float kEscortFar = 250;
constexpr double kNotMine = 3000;               // điểm hái thuộc phần người khác coi như xa thêm chừng này
constexpr std::uint64_t kMobMs = 30000;         // một con quái thường không mất máu suốt chừng này thì bỏ qua
constexpr std::uint64_t kTurnMs = 20000;        // người nộp đồ không nộp được thì tới lượt người kế
constexpr std::uint64_t kPortalMs = 10000;      // đứng trong cổng chừng này mà chưa được đưa đi thì bước ra rồi vào lại
constexpr int kLeaveTries = 3;
constexpr int kTooStrong = 3;                   // cả đội dồn vào mà Hunter bỏ cuộc chừng này lần liền, giữa chừng không tiến triển: quá sức
constexpr int kRefusals = 2;                    // nộp không được chừng này lần thì đi kiếm thêm
constexpr std::uint64_t kRefillMs = 60000;      // kiếm thêm chừng này rồi nộp lại
constexpr std::uint64_t kLookMs = 3000;         // đứng ở chỗ cơ quan chừng này mà vẫn không thấy nó là nó không còn
constexpr float kStanding = 80;                 // người đứng cách cơ quan chừng này là đang giữ nó
constexpr std::uint64_t kStationMs = 15000;     // mở cùng lúc chừng này chưa xong thì xem lại có cơ quan nào chưa ai đứng
const std::vector<int> kAccept{1};              // hội thoại do C# dựng: nút thứ nhất là -1 trên dây (MilitaryCamp_Script_Main.ShowDialog)

struct Spotted { std::int64_t actor = 0; contracts::Point at; std::string name; };

class MilitaryCamp final : public Activity {
    // Việc đang làm; sang nhiệm vụ khác thì bỏ hết.
    struct Work {
        int task = -1;
        std::uint64_t since = 0;
        std::set<std::size_t> searched;                  // chỗ đã tới xem mà chưa thấy gì
        std::map<std::string, contracts::Point> known;   // ordered: cơ quan đã thấy đứng ở đâu
        std::set<std::size_t> opened;                    // protect: cơ quan mình đã mở từ lần nổ trước
        std::uint64_t refill_until = 0;                  // give: đang kiếm thêm tới lúc nào
        int picked = 0;                                  // unlucky: lượt đã chọn số
        std::uint64_t station_at = 0; int shifts = 0;    // together: nhận cơ quan lúc nào, đã xem lại mấy lần
        int count = 0;                                   // protect: số trên bảng lần trước
        int refusals = 0;                                // give: số lần nộp không được
        std::optional<contracts::Point> station;         // together: cơ quan của mình
    };
    struct Run {
        const CampEvent* event = nullptr;
        std::uint64_t at = 0, moved_at = 0;              // moved_at: lần cuối thấy tiến triển
        std::int64_t exp = 0;
        int downs = 0, stage = -1;
        bool down = false, lost = false;
        bool waiting = false;                            // xong phần mình, chỉ còn chờ đồng đội
        bool focus = false;                              // có con một mình hạ không nổi: cả đội dồn vào một con
        int too_strong = 0;
        int leave_fails = 0;
        CampBoard board;
        std::string told;                                // bảng lần trước, để biết có tiến triển
        std::vector<contracts::CampPortal> portals;      // cổng đang có
        std::optional<CampPaths> paths;
        std::set<std::size_t> doors;                     // các cửa của tầng đã mở
        std::optional<std::uint64_t> key_at;             // tới chỗ cơ quan mở cửa từ lúc nào
        std::map<std::int64_t, std::int64_t> hp;         // trùm, quái rơi đồ -> máu thấp nhất đã thấy
        std::int64_t goods = 0;                          // số món nhiệm vụ trong túi lần trước
        std::optional<std::uint64_t> in_portal;
        Work work;
    };
    struct Outing {
        bool gathering = false, formed = false;
        std::uint64_t until = 0, wait_until = 0, steady_since = 0;
        std::set<std::int64_t> members;
        std::int64_t leader = 0;
        std::size_t asked = 0;                           // đã xin tới phó bản thứ mấy trong choices
    };
    struct Mob { std::int64_t actor = 0, hp = 0; std::uint64_t since = 0; };
    struct Talk { int npc = 0; contracts::Point at; std::vector<int> path; bool leaving = false; };
    struct Press { std::int64_t actor = 0; std::uint64_t collect = 0; std::size_t index = SIZE_MAX, door = SIZE_MAX; };
    struct Unfinished { int map = 0; std::int64_t until = 0; };   // until: giờ máy chủ phó bản hết giờ

    const std::string id_ = "military_camp";
    MilitaryCampPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<MilitaryCampDef> def_;
    std::string bad_data_, reason_, skipped_, stuck_;
    ServerTrip trip_{"military_camp"};
    SceneTouch touch_{"military_camp"};
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::uint64_t next_ = 0, reviewed_at_ = 0, talk_after_ = 0;
    std::optional<Run> run_;
    Outing outing_;
    std::optional<Mob> mob_;
    std::map<std::int64_t, std::uint64_t> ignored_;      // quái, vật bấm không được -> tới lúc nào
    std::optional<Talk> talk_;
    std::optional<Press> press_;
    std::optional<std::int64_t> box_;                    // khung nhập số server vừa mở
    bool gave_up_ = false;                               // đã tính lần Hunter bỏ cuộc gần nhất; tới lần giao kế thì câu đó là chuyện cũ
    std::optional<std::uint64_t> returning_, returned_at_;   // bắt đầu quay lại, tới chỗ NPC lúc nào
    std::optional<std::uint64_t> skip_until_;            // giờ hẹn đã thôi (mốc hết giờ gom)
    std::deque<std::uint64_t> downs_;                    // các lần ngã trong một giờ qua
    // ----- Trí nhớ -----
    std::int64_t week_no_ = -1, day_ = -1;               // theo giờ máy chủ; -1: chưa có
    MilitaryCampRecord record_;
    std::optional<Unfinished> unfinished_;               // phó bản đang đi dở, để vào lại khi bị ra ngoài
    int misses_ = 0;                                     // số lần hẹn hỏng trong day_

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    [[nodiscard]] static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    [[nodiscard]] static float apart(contracts::Point a, contracts::Point b) { return ServerTrip::apart(a, b); }
    [[nodiscard]] std::optional<std::uint64_t> meeting_now(std::uint64_t now) const {
        return xoyo_meeting(now, ms("military_camp_party_every_ms"), ms("military_camp_party_offset_ms"), ms("military_camp_party_wait_ms"));
    }
    [[nodiscard]] std::optional<std::uint64_t> meeting_until(std::uint64_t now) const {
        const auto until = meeting_now(now);
        return until && until != skip_until_ ? until : std::nullopt;
    }
    [[nodiscard]] int need() const { return military_camp_people(*def_, int(config_->integer("military_camp_min_people"))); }
    [[nodiscard]] std::string headcount(std::size_t have) const { return "có " + std::to_string(have) + "/" + std::to_string(need()) + " người"; }
    [[nodiscard]] double rate() const { return ports_.hunter.boss_rate() > 0 ? ports_.hunter.boss_rate() : ports_.hunter.usual_rate(); }
    [[nodiscard]] std::uint64_t kill_ms() const { return ms("hunt_max_kill_ms"); }
    [[nodiscard]] int stronger() const { return int(config_->integer("military_camp_stronger_percent")); }
    [[nodiscard]] std::vector<int> choices(int level, const CampTeam& team) const { return military_camp_choices(*def_, record_, level, team, kill_ms(), stronger()); }
    // Phó bản đang đi dở mà mình đang ở ngoài: chọn lại ở NPC là vào tiếp. nullptr: không có.
    [[nodiscard]] const CampEvent* to_return(std::uint64_t now) const {
        if (run_ || !unfinished_ || !config_ || !config_->flag("activity_military_camp")) return nullptr;
        const auto at = trip_.server_ms(now);
        return at && at + kMilitaryCampReturnMs <= unfinished_->until ? event_at(unfinished_->map) : nullptr;
    }
    [[nodiscard]] const CampEvent* event_at(int map) const {
        for (const auto& e : def_->events) if (e.map == map) return &e;
        return nullptr;
    }
    [[nodiscard]] static std::int64_t in_bag(const GameIo& io, int item) {
        std::int64_t n = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0)) {
            const ktmcore::state::Entity goods(row);
            if (goods.number(2) == item && goods.number(9) > 0) n += goods.number(9);
        }
        return n;
    }
    // Còn ô trống theo cách server đếm: đồ đang mặc không chiếm ô túi.
    [[nodiscard]] static bool bag_open(const GameIo& io) {
        std::int64_t used = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0)) {
            const ktmcore::state::Entity goods(row);
            if (goods.number(7) == 0 && goods.number(9) > 0 && goods.number(3) < 0) ++used;
        }
        const auto slots = role(io, 25);
        return slots <= 0 || used < slots;   // 0: server chưa báo số ô
    }

    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi"). Không gồm giờ hẹn.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!bad_data_.empty()) return bad_data_;
        if (day_ < 0) return "chờ giờ máy chủ";
        const int level = int(role(io, 5));
        if (level < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (io.view.server_state->team.id() >= 0 && !ports_.squad.view(io).in_team) return "đang ở đội khác";
        if (record_.rounds >= def_->rounds_per_day) return "hết " + std::to_string(def_->rounds_per_day) + " lượt hôm nay";
        if (misses_ >= kMilitaryCampMisses) return "hôm nay hẹn " + std::to_string(misses_) + " lần không vào được";
        if (rate() <= 0) return "chưa đo được sức đánh";
        const CampTeam team{level, rate(), need()};
        if (std::none_of(def_->events.begin(), def_->events.end(), [&](const auto& e) { return military_camp_fit(e, team, kill_ms()); }))
            return "quái Quân doanh quá sức đội " + std::to_string(need()) + " người";
        if (choices(level, team).empty()) return "đã thua các phó bản vừa sức, chờ mạnh hơn " + std::to_string(stronger()) + "%";
        if (!bag_open(io)) return "túi đầy, không nhận được nguyên liệu nhiệm vụ";
        return {};
    }
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "military_camp=FAIL reason=" << why << "\n" << std::flush; }
    TickResult broken(const std::string& why) { fail(why); return TickResult::failed; }
    // Đứng yên trong phó bản: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "military_camp=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }

    // ----- Vào, ra -----
    void begin(const GameIo& io, const CampEvent& event, bool count) {
        run_.emplace();
        run_->event = &event;
        run_->at = run_->moved_at = io.now_ms;
        stuck_.clear();
        ignored_.clear();
        if (count) ++record_.rounds;
        if (const auto at = trip_.server_ms(io.now_ms); at && (!unfinished_ || unfinished_->map != event.map)) unfinished_ = Unfinished{event.map, at + std::int64_t(event.duration_ms)};
        outing_ = {};
        std::cout << "military_camp=ENTER event=" << event.name << " round=" << (count ? record_.rounds : 0) << " size=" << ports_.squad.view(io).members.size() << "\n" << std::flush;
    }
    void finish(const GameIo& io) {
        std::cout << "military_camp=END done=" << int(run_->board.done) << " stage=" << run_->stage + 1 << "/" << run_->event->stages.size() << " minutes=" << (io.now_ms - run_->at) / 60000
                  << " exp=" << run_->exp << " downs=" << run_->downs << "\n" << std::flush;
        ports_.mover.avoid(run_->event->map, {});
        run_.reset();
        talk_.reset(); press_.reset(); box_.reset(); mob_.reset();
        if (to_return(io.now_ms)) trip_.reset_talk();   // còn vào lại được: giữ đội
        else { unfinished_.reset(); drop(io.now_ms); }
    }
    void lose(const GameIo& io, const std::string& why) {
        if (std::exchange(run_->lost, true)) return;
        unfinished_.reset();
        const auto power = military_camp_power({0, rate(), seat(io).people});
        if (why != "teammates") record_.lost[run_->event->map] = std::floor(power);
        std::cout << "military_camp=LOSE why=" << why << " power=" << std::int64_t(power) << "\n" << std::flush;
    }

    // ----- Bảng tiến độ và tầng -----
    void read_board(const ktmcore::serialization::Object& row, std::uint64_t now) {
        std::vector<std::string> lines;
        std::string all;
        for (const auto& [key, value] : row)
            if (const auto* list = std::get_if<ktmcore::serialization::List>(&value.data); list && key == 3)
                for (const auto& v : *list) if (const auto* s = std::get_if<std::string>(&v.data)) { lines.push_back(*s); all += *s + "\n"; }
        auto board = military_camp_board(*run_->event, lines);
        if (board.stage < 0 && !board.done) return;
        if (all != run_->told) { run_->told = std::move(all); progressed(now); }
        if (board.done && !run_->board.done) { ++record_.completed; unfinished_.reset(); }
        if (!board.done && board.stage != run_->stage) enter_stage(board.stage);
        run_->board = std::move(board);
    }
    void progressed(std::uint64_t now) { run_->moved_at = now; run_->too_strong = 0; }
    void enter_stage(int stage) {
        run_->stage = stage;
        run_->work = {};
        run_->portals.clear();
        run_->doors.clear();
        run_->key_at.reset();
        const auto& stages = run_->event->stages;
        for (int s = 0; s <= stage; ++s) for (const auto& p : stages[std::size_t(s)].portals) if (s < stage || p.at_start) run_->portals.push_back(p);
        plan_paths();
        std::cout << "military_camp=STAGE index=" << stage + 1 << " of=" << stages.size() << "\n" << std::flush;
    }
    // Cửa chưa mở là chỗ không được bước vào, như bẫy.
    void plan_paths() {
        const auto& stage = run_->event->stages[std::size_t(run_->stage)];
        auto traps = stage.traps;
        for (std::size_t i = 0; i < stage.barriers.size(); ++i) if (!run_->doors.contains(i)) traps.push_back({stage.barriers[i].at, stage.barriers[i].radius, 0});
        if (const auto* map = data_->map(run_->event->map)) run_->paths.emplace(*map, run_->portals, traps);
        std::vector<contracts::SpawnArea> avoid;
        for (const auto& p : run_->portals) avoid.push_back({p.at, contracts::kCampPortalRadius + CampPaths::kMargin / 2, 0});
        for (const auto& t : traps) avoid.push_back({t.at, t.radius + CampPaths::kMargin / 2, 0});
        ports_.mover.avoid(run_->event->map, std::move(avoid));
    }
    void set_door(std::size_t index, bool open) {
        if (open ? !run_->doors.insert(index).second : !run_->doors.erase(index)) return;
        run_->key_at.reset();
        plan_paths();
        std::cout << "military_camp=DOOR index=" << index + 1 << " open=" << int(open) << "\n" << std::flush;
    }
    [[nodiscard]] CampSeat seat(const GameIo& io) const {
        // Bảng đội của server, kể cả khi đội không do Squad lập (vừa bật lại); không còn đội thì những người thấy được.
        // Vừa vào thì bảng đội còn ghi map cũ của đồng đội: cả đội vào cùng lúc, tính đủ đội.
        std::set<std::int64_t> inside;
        const auto& world = *io.view.server_state;
        const bool fresh = io.now_ms < run_->at + kTeamMapMs;
        for (const auto& m : ports_.squad.view(io).members) if (fresh || m.map == run_->event->map) inside.insert(m.role);
        for (const auto& m : world.team.members().rows) if (fresh || m.map == run_->event->map) inside.insert(m.id);
        if (inside.empty()) for (const auto& [id, peer] : world.character.peers) if (peer) inside.insert(id);
        return military_camp_seat(io.view.session.role_id, inside);
    }
    [[nodiscard]] const std::vector<CampTask>& tasks() const { return run_->event->stages[std::size_t(run_->stage)].tasks; }
    [[nodiscard]] static bool mine_done(const GameIo& io, const CampTask& t) {
        return t.kind == CampTaskKind::collect && t.each_member && std::all_of(t.items.begin(), t.items.end(), [&](const auto& i) { return in_bag(io, i.first) >= i.second; });
    }

    // ----- Trong lượt -----
    TickResult play(GameIo& io) {
        auto& run = *run_;
        if (role(io, 16) <= 0) return fallen(io);
        if (touch_.pending()) return press(io);
        if (box_) return answer_box(io);
        if (trip_.pending() && talk_) return talk(io);
        const auto limit = run.event->duration_ms / kMilitaryCampStuckPart;
        if (!run.board.done && io.now_ms >= run.moved_at + limit) lose(io, run.waiting ? "teammates" : "stuck");
        if (run.board.done) {
            if (const auto r = halt(io); r != TickResult::idle) return r;
            reason_ = "xong phó bản, chờ server đưa ra";
            return TickResult::idle;
        }
        if (run.lost) if (auto r = leave(io)) return *r;
        if (run.stage < 0 || !run.paths) return stuck("chờ bảng tiến độ của server");
        const CampTask* task = nullptr;
        for (const auto& [index, text] : run.board.tasks) {
            const auto& t = tasks()[std::size_t(index)];
            if (mine_done(io, t)) continue;
            if (run.work.task != index) {
                run.work = {};
                run.work.task = index;
                run.work.since = io.now_ms;
                std::cout << "military_camp=TASK stage=" << run.stage + 1 << " id=" << t.id << " kind=" << int(t.kind) << "\n" << std::flush;
            }
            task = &t;
            break;
        }
        const auto here = ServerTrip::position(io);
        run.waiting = !task;
        if (!task) {
            if (auto r = defend(io, here)) return *r;
            if (const auto r = halt(io); r != TickResult::idle) return r;
            reason_ = run.board.tasks.empty() ? "chờ server giao nhiệm vụ" : "xong phần mình, chờ đồng đội";
            return TickResult::idle;
        }
        const auto& progress = run.board.tasks.at(run.work.task);
        reason_ = "tầng " + std::to_string(run.stage + 1) + "/" + std::to_string(run.event->stages.size()) + ": " + task->name + (progress.empty() ? "" : " (" + progress + ")");
        switch (task->kind) {
            case CampTaskKind::collect: return collect(io, *task);
            case CampTaskKind::boss: return fight(io, task->foes.front(), 0);
            case CampTaskKind::give: return give(io, *task);
            case CampTaskKind::summon: return progress.empty() ? open_at(io, task->triggers.front(), task->spots.front(), 0) : clear_foes(io, *task);
            case CampTaskKind::escort: return escort(io, *task);
            case CampTaskKind::ordered: return ordered(io, *task, progress);
            case CampTaskKind::open: return open_at(io, task->triggers.front(), task->spots.front(), 0);
            case CampTaskKind::guess: return guess(io, *task, progress);
            case CampTaskKind::together: return together_open(io, *task);
            case CampTaskKind::protect: return protect(io, *task, progress);
            case CampTaskKind::loot: return loot(io, *task);
            case CampTaskKind::unlucky: return unlucky(io, *task, progress);
        }
        return stuck("nhiệm vụ lạ: " + task->name);
    }

    // ----- Đi, đánh -----
    // Tới cách at không quá reach. nullopt: đang ở đó và đứng yên, hoặc không đi được.
    std::optional<TickResult> walk(GameIo& io, contracts::Point at, float reach, const char* why) {
        auto& run = *run_;
        const auto here = ServerTrip::position(io);
        const auto step = run.paths->next(here, at);
        const bool through = step && *step >= 0;
        if (!through && apart(here, at) <= std::max(reach, tolerance())) {
            if (moving_) { ports_.mover.cancel(); return drive_mover(io); }
            return {};
        }
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (!step) {
            if (auto r = unlock(io)) return *r;
            return stuck("không có đường tới " + std::to_string(at.x) + "," + std::to_string(at.y));
        }
        auto goal = at;
        if (through) {
            const auto& door = run.portals[std::size_t(*step)];
            goal = door.at;
            if (apart(here, goal) <= tolerance()) {
                if (!run.in_portal) { run.in_portal = io.now_ms; std::cout << "military_camp=PORTAL index=" << *step << "\n" << std::flush; }
                if (io.now_ms < *run.in_portal + kPortalMs) return moving_ ? drive_mover(io) : TickResult::working;
                goal = step_out(door);   // server chỉ đưa người vừa bước vào
            } else if (run.in_portal) {
                if (apart(here, goal) > float(contracts::kCampPortalRadius)) run.in_portal.reset();
                else if (io.now_ms >= *run.in_portal + kPortalMs) goal = step_out(door);
            }
        } else run.in_portal.reset();
        if (ports_.mover.go({run.event->map, goal, 0, std::string("military_camp ") + why})) { moving_ = true; return drive_mover(io); }
        // Vừa bị cổng đưa đi thì Mover còn đợi lập lại đường: để nó làm nốt rồi nhận đích mới.
        if (ports_.mover.status().busy) { moving_ = true; return drive_mover(io); }
        moving_ = false;
        (void)stuck("không đi được: " + ports_.mover.status().reason);
        return {};
    }
    // Mở một cửa đang chặn: đội chia nhau theo các cơ quan tới được, nên tự tách hai ngả. nullopt: không có cơ quan nào tới được.
    std::optional<TickResult> unlock(GameIo& io) {
        auto& run = *run_;
        const auto& doors = run.event->stages[std::size_t(run.stage)].barriers;
        const auto here = ServerTrip::position(io);
        std::vector<std::size_t> shut;
        for (std::size_t i = 0; i < doors.size(); ++i) if (!run.doors.contains(i) && run.paths->next(here, doors[i].key_at)) shut.push_back(i);
        if (shut.empty()) return {};
        const auto index = shut[std::size_t(seat(io).rank) % shut.size()];
        const auto& door = doors[index];
        reason_ = "mở " + door.name + " bằng " + door.key.name;
        for (const auto& p : visible(io, door.key)) if (apart(p.at, door.key_at) <= kSight) return press_at(io, p, door.key.collect_ms, SIZE_MAX, index);
        if (auto r = walk(io, door.key_at, tolerance(), "key")) return r;
        if (!run.key_at) run.key_at = io.now_ms;
        if (io.now_ms >= *run.key_at + kLookMs) set_door(index, true);   // cơ quan bấm rồi thì biến mất: có người mở trước khi mình vào
        return TickResult::idle;
    }
    // Chỗ đi bộ được gần nhất ở ngoài cổng.
    [[nodiscard]] contracts::Point step_out(const contracts::CampPortal& door) const {
        const auto* map = data_->map(run_->event->map);
        for (int r = contracts::kCampPortalRadius + CampPaths::kMargin; r <= 3 * contracts::kCampPortalRadius; r += CampPaths::kMargin)
            for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}) {
                const contracts::Point p{door.at.x + dx * r, door.at.y + dy * r};
                if (map && map->cell > 0 && p.x >= 0 && p.y >= 0 && p.x < map->width && p.y < map->height &&
                    map->walkable[std::size_t(p.x / map->cell) * std::size_t(map->rows) + std::size_t(p.y / map->cell)] == 1) return p;
            }
        return door.at;
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult drive_hunter(GameIo& io) {
        return ports_.hunter.tick(io) == TickResult::failed ? broken("hunt: " + ports_.hunter.status().reason) : TickResult::working;
    }
    // Thôi đánh; đòn đang chờ server thì làm nốt.
    TickResult rest(GameIo& io) {
        if (!hunting_) return TickResult::idle;
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        return hunting_ ? drive_hunter(io) : TickResult::idle;
    }
    // Thôi cả đánh lẫn đi.
    TickResult halt(GameIo& io) {
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (!moving_) return TickResult::idle;
        ports_.mover.cancel();
        return drive_mover(io);
    }
    // actor 0: con nào cùng mã cũng được.
    // must: quái thường phải hạ mới qua được. crowd: cả đội cùng đánh con này.
    TickResult fight(GameIo& io, const contracts::XoyoFoe& foe, std::int64_t actor, bool must = false, bool crowd = false) {
        auto& run = *run_;
        const auto here = ServerTrip::position(io);
        if (run.paths->next(here, foe.at) != -1) return walk(io, foe.at, kSight, "foe").value_or(TickResult::idle);
        if (must && hunting_ && !gave_up_) if (const auto why = ports_.hunter.too_strong(); why && why->monster == foe.monster) return give_up(io, foe);
        HuntGoal goal{run.event->map, foe.monster, 0, 0, 0, id_};
        goal.special = foe.boss;
        goal.party = foe.boss || crowd ? seat(io).people : 1;
        goal.actor = actor;
        goal.areas = {{foe.at, 0, 1}};
        const bool accepted = ports_.hunter.hunt(goal);
        if (accepted) gave_up_ = false;
        if (!accepted && !ports_.hunter.status().busy) {
            if (const auto weak = ports_.hunter.too_strong(); must && weak && weak->monster == foe.monster) return give_up(io, foe);
            const auto why = "trong Quân doanh: " + ports_.hunter.status().reason;
            ports_.hunter.stop();   // Hunter bỏ cuộc giữa đường thì chỉ nhận lại sau stop
            hunting_ = false;
            if (actor) { ignored_[actor] = io.now_ms + kMobMs; mob_.reset(); }
            if (foe.boss) if (auto r = walk(io, foe.at, tolerance(), "boss")) return *r;
            return stuck(why);
        }
        if (moving_) { ports_.mover.cancel(); moving_ = false; }
        hunting_ = true;
        return drive_hunter(io);
    }
    // Hunter kết luận quái thường phải hạ quá sức: gọi cả đội dồn vào, dồn rồi vẫn vậy thì thua.
    TickResult give_up(GameIo& io, const contracts::XoyoFoe& foe) {
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        gave_up_ = true;
        mob_.reset();
        if (!run_->focus && seat(io).people > 1) {
            run_->focus = true;
            std::cout << "military_camp=FOCUS monster=" << foe.monster << "\n" << std::flush;
        } else if (seat(io).people <= 1 || ++run_->too_strong >= kTooStrong) lose(io, "too-strong");
        return TickResult::idle;
    }
    [[nodiscard]] bool ignored(std::int64_t actor, std::uint64_t now) const { const auto it = ignored_.find(actor); return it != ignored_.end() && now < it->second; }
    // Hạ con quái thường gần around nhất trong bán kính radius, thuộc foes. nullopt: không có con nào.
    std::optional<TickResult> hit(GameIo& io, const std::vector<const contracts::XoyoFoe*>& foes, contracts::Point around, float radius) {
        const auto& monsters = io.view.server_state->population.monsters;
        const auto foe_of = [&](const ktmcore::state::Entity& m) -> const contracts::XoyoFoe* {
            const contracts::Point at{int(m.number(6)), int(m.number(7))};
            const contracts::XoyoFoe* best = nullptr;   // bãi gần nhất của con cùng mã, để mục tiêu của Hunter không đổi theo từng bước chân
            for (const auto* f : foes) if (f->monster == m.number(11) && (!best || apart(f->at, at) < apart(best->at, at))) best = f;
            return best;
        };
        if (mob_) {
            const auto it = monsters.find(mob_->actor);
            if (it == monsters.end() || !it->second || it->second->number(9) <= 0) mob_.reset();
            else {
                if (it->second->number(9) < mob_->hp) { mob_->hp = it->second->number(9); mob_->since = io.now_ms; }
                const auto* f = foe_of(*it->second);
                if (!f || io.now_ms >= mob_->since + kMobMs) { ignored_[mob_->actor] = io.now_ms + kMobMs; mob_.reset(); }
                else return fight(io, *f, mob_->actor);
            }
        }
        const ktmcore::state::Entity* best = nullptr;
        float far = radius;
        for (const auto& [actor, m] : monsters) {
            if (!m || m->number(9) <= 0 || ignored(actor, io.now_ms) || !foe_of(*m)) continue;
            const contracts::Point at{int(m->number(6)), int(m->number(7))};
            if (const auto d = apart(around, at); d <= far && run_->paths->next(ServerTrip::position(io), at) == -1) { far = d; best = m.get(); }
        }
        if (!best) return {};
        mob_ = Mob{best->number(1), best->number(9), io.now_ms};
        return fight(io, *foe_of(*best), mob_->actor);
    }
    // Quái thường phải hạ: mỗi người một bãi (thứ i trong spots). Một mình hạ quá hunt_max_kill_ms thì cả đội dồn vào con đang ít máu nhất.
    TickResult cull(GameIo& io, const std::vector<contracts::XoyoFoe>& spots, const std::string& what) {
        const auto s = seat(io);
        const auto here = ServerTrip::position(io);
        const auto number = [&](const ktmcore::state::Entity& m) {
            const contracts::Point at{int(m.number(6)), int(m.number(7))};
            std::size_t near = spots.size();
            for (std::size_t i = 0; i < spots.size(); ++i) if (spots[i].monster == m.number(11) && (near == spots.size() || apart(spots[i].at, at) < apart(spots[near].at, at))) near = i;
            return near;
        };
        const auto& monsters = io.view.server_state->population.monsters;
        const ktmcore::state::Entity* best = nullptr;
        double least = 0;
        bool crowd = false;
        const auto consider = [&](const ktmcore::state::Entity& m, std::int64_t actor) {
            const auto spot = number(m);
            if (m.number(9) <= 0 || spot == spots.size() || ignored(actor, io.now_ms)) return;
            const contracts::Point at{int(m.number(6)), int(m.number(7))};
            const auto whole = std::max(m.number(9), m.number(10));
            const bool all = s.people > 1 && (run_->focus || military_camp_focus(whole, rate(), kill_ms())), hurt = m.number(9) < whole;
            double cost = apart(here, at);
            if (all) { if (hurt) cost = -2 + double(m.number(9)) / double(whole); }              // luôn đứng trước con chưa ai đánh
            else if (mob_ && mob_->actor == actor) cost = -3;                                     // đang đánh thì đánh nốt
            else cost += (int(spot) % s.people == s.rank ? 0 : kNotMine) + (hurt ? kNotMine : 0);   // con của đồng đội thì để họ
            if (best && cost >= least) return;
            if (run_->paths->next(here, at) != -1) return;
            best = &m; least = cost; crowd = all;
        };
        for (const auto& [actor, m] : monsters) if (m) consider(*m, actor);
        if (!best) {
            mob_.reset();
            std::vector<contracts::Point> places;
            for (const auto& f : spots) places.push_back(f.at);
            return search(io, places, run_->focus ? CampSeat{} : s, what);
        }
        run_->work.searched.clear();
        const auto actor = best->number(1), hp = best->number(9);
        if (!mob_ || mob_->actor != actor) mob_ = Mob{actor, hp, io.now_ms};
        if (hp < mob_->hp) { mob_->hp = hp; mob_->since = io.now_ms; }
        if (io.now_ms >= mob_->since + kMobMs) { ignored_[actor] = io.now_ms + kMobMs; mob_.reset(); return TickResult::idle; }
        return fight(io, spots[number(*best)], actor, true, crowd);
    }
    std::optional<TickResult> defend(GameIo& io, contracts::Point around) {
        if (run_->stage < 0) return {};
        std::vector<const contracts::XoyoFoe*> foes;
        const auto& stage = run_->event->stages[std::size_t(run_->stage)];
        for (const auto& f : stage.foes) foes.push_back(&f);
        for (const auto& t : stage.tasks) {
            for (const auto& f : t.guards) foes.push_back(&f);
            if (t.kind == CampTaskKind::summon) for (const auto& f : t.foes) foes.push_back(&f);
        }
        return hit(io, foes, around, kGuard);
    }

    // ----- Bấm vật trong cảnh -----
    [[nodiscard]] std::vector<Spotted> visible(const GameIo& io, const contracts::CampTrigger& t, bool named = true) const {
        std::vector<Spotted> out;
        std::set<std::int64_t> seen;
        const auto& plants = io.view.server_state->population.plants;
        const auto add = [&](const ktmcore::state::Record& r) {
            if (r && r->number(2) == t.code && (!named || r->text(3) == t.name) && !ignored(r->number(1), io.now_ms) && seen.insert(r->number(1)).second)
                out.push_back({r->number(1), {int(r->number(4)), int(r->number(5))}, r->text(3)});
        };
        for (const auto& [actor, r] : plants.live) add(r);
        for (const auto& r : plants.pending) add(r);
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::tuple{a.at.x, a.at.y, a.actor} < std::tuple{b.at.x, b.at.y, b.actor}; });
        return out;
    }
    TickResult press_at(GameIo& io, const Spotted& what, std::uint64_t collect, std::size_t index, std::size_t door = SIZE_MAX) {
        if (auto r = walk(io, what.at, float(config_->integer("gather_reach")), "open")) return *r;
        if (auto r = defend(io, what.at)) return *r;
        if (const auto r = halt(io); r != TickResult::idle) return r;
        if (apart(ServerTrip::position(io), what.at) > std::max(tolerance(), float(config_->integer("gather_reach")))) { ignored_[what.actor] = io.now_ms + kMobMs; return TickResult::idle; }
        press_ = Press{what.actor, collect, index, door};
        return press(io);
    }
    TickResult press(GameIo& io) {
        const auto before = "map=" + std::to_string(ServerTrip::here(io)) + ";stage=" + std::to_string(run_->stage + 1);
        if (!press_) return touch_.drop(io, "work changed") ? TickResult::working : broken("nhật ký không nhận kết quả");
        switch (touch_.press(io, press_->actor, press_->collect, ms("reply_ms"), before)) {
            case SceneTouch::Touched::working: return TickResult::working;
            case SceneTouch::Touched::failed: return broken("nhật ký không nhận kết quả");
            case SceneTouch::Touched::opened:
                if (press_->index != SIZE_MAX) run_->work.opened.insert(press_->index);
                if (press_->door != SIZE_MAX) set_door(press_->door, true);
                break;
            case SceneTouch::Touched::missed: break;   // bị đánh giữa chừng, hoặc người khác vừa lấy mất: nhịp sau nhìn lại
        }
        press_.reset();
        return TickResult::working;
    }
    // Cơ quan biết chắc chỗ đứng.
    TickResult open_at(GameIo& io, const contracts::CampTrigger& t, contracts::Point at, std::size_t index) {
        const auto seen = visible(io, t);
        const auto near = std::min_element(seen.begin(), seen.end(), [&](const auto& a, const auto& b) { return apart(a.at, at) < apart(b.at, at); });
        if (near != seen.end() && apart(near->at, at) <= kSight) return press_at(io, *near, t.collect_ms, index);
        if (auto r = walk(io, at, tolerance(), "trigger")) return *r;
        return stuck("chưa thấy " + t.name);
    }
    // Tới lần lượt các chỗ có thể có vật, chỗ của mình trước.
    TickResult search(GameIo& io, const std::vector<contracts::Point>& spots, CampSeat s, const std::string& what) {
        auto& searched = run_->work.searched;
        const auto here = ServerTrip::position(io);
        std::size_t best = spots.size();
        double least = 0;
        for (std::size_t i = 0; i < spots.size(); ++i) {
            if (searched.contains(i)) continue;
            const double cost = apart(here, spots[i]) + (int(i) % s.people == s.rank ? 0 : kNotMine);
            if (best == spots.size() || cost < least) { best = i; least = cost; }
        }
        if (best == spots.size()) { searched.clear(); return stuck("chưa thấy " + what); }
        if (auto r = walk(io, spots[best], kSight, "search")) return *r;
        searched.insert(best);
        return TickResult::working;
    }

    // ----- Từng loại nhiệm vụ -----
    TickResult collect(GameIo& io, const CampTask& t) {
        if (!bag_open(io) && in_bag(io, t.items.front().first) == 0) return stuck("túi đầy, không hái được " + t.triggers.front().name);
        const auto s = seat(io);
        const auto here = ServerTrip::position(io);
        const auto points = visible(io, t.triggers.front());
        const Spotted* best = nullptr;
        double least = 0;
        for (const auto& p : points) {
            std::size_t near = 0;
            for (std::size_t i = 1; i < t.spots.size(); ++i) if (apart(t.spots[i], p.at) < apart(t.spots[near], p.at)) near = i;
            const double cost = apart(here, p.at) + (int(near) % s.people == s.rank ? 0 : kNotMine);
            if (!best || cost < least) { best = &p; least = cost; }
        }
        if (!best) return search(io, t.spots, s, t.triggers.front().name);
        run_->work.searched.clear();
        return press_at(io, *best, t.triggers.front().collect_ms, SIZE_MAX);
    }
    TickResult give(GameIo& io, const CampTask& t) {
        // Mình thiếu phần phải có, hoặc cả đội nộp mãi không được (có người mang đồ bỏ đi): kiếm thêm một lúc rồi nộp lại.
        auto& work = run_->work;
        if (work.refusals >= kRefusals) { work.refusals = 0; work.refill_until = io.now_ms + kRefillMs; }
        for (const auto& [item, count] : t.items) {
            if ((!t.each_member && io.now_ms >= work.refill_until) || in_bag(io, item) >= count) continue;
            for (const auto& from : tasks()) {
                if (std::none_of(from.items.begin(), from.items.end(), [&](const auto& i) { return i.first == item; })) continue;
                if (from.kind == CampTaskKind::collect) return collect(io, from);
                if (from.kind == CampTaskKind::loot) return loot(io, from);
            }
        }
        const auto s = seat(io);
        if (auto r = walk(io, t.at, tolerance(), "give")) return *r;
        if (auto r = defend(io, t.at)) return *r;
        if (const auto r = halt(io); r != TickResult::idle) return r;
        if (int((io.now_ms - run_->work.since) / kTurnMs) % s.people != s.rank) return TickResult::idle;   // chờ người có lượt nộp
        return converse(io, {t.npc, t.at, kAccept, false});
    }
    TickResult clear_foes(GameIo& io, const CampTask& t) {
        return cull(io, t.foes, "quái của " + t.name);
    }
    // Mình đủ món rồi vẫn hạ tiếp tới khi bảng báo xong: server đưa món cho đồng đội còn thiếu.
    TickResult loot(GameIo& io, const CampTask& t) {
        std::vector<contracts::XoyoFoe> spots;
        for (const auto& f : run_->event->stages[std::size_t(run_->stage)].foes) if (f.monster == t.drop) spots.push_back(f);
        return cull(io, spots, "quái rơi đồ của " + t.name);
    }
    // Đoán số xui: số nào cũng như nhau, mỗi người một số để không ai trúng cùng lúc cả đội.
    TickResult unlucky(GameIo& io, const CampTask& t, const std::string& progress) {
        if (auto r = walk(io, t.at, tolerance(), "pick")) return *r;
        if (auto r = defend(io, t.at)) return *r;
        if (const auto r = halt(io); r != TickResult::idle) return r;
        const auto round = military_camp_count(progress);
        if (!round) return stuck("chờ bảng tiến độ của server");
        if (run_->work.picked == round->first) { reason_ = "đã chọn số, chờ đồng đội"; return TickResult::idle; }
        return converse(io, {t.npc, t.at, {1 + (seat(io).rank + round->first) % t.choices}, false});
    }
    // Lựa chọn vừa gửi là của lượt ghi trên bảng lúc đó: server chỉ báo bằng một câu, không mở hội thoại. Chọn trễ thì lượt sau chọn lại.
    void note_pick() {
        if (!talk_ || talk_->leaving || !trip_.chosen() || run_->stage < 0 || run_->work.task < 0 || tasks()[std::size_t(run_->work.task)].kind != CampTaskKind::unlucky) return;
        const auto line = run_->board.tasks.find(run_->work.task);
        const auto round = line == run_->board.tasks.end() ? std::nullopt : military_camp_count(line->second);
        if (!round || run_->work.picked == round->first) return;
        run_->work.picked = round->first;
        std::cout << "military_camp=PICK round=" << round->first << "\n" << std::flush;
    }
    TickResult escort(GameIo& io, const CampTask& t) {
        for (const auto& [actor, m] : io.view.server_state->population.monsters) {
            if (!m || m->number(11) != t.npc) continue;
            const contracts::Point at{int(m->number(6)), int(m->number(7))};
            const auto here = ServerTrip::position(io);
            if (apart(here, at) > float(t.radius) / 2) mob_.reset();   // đừng mải đánh mà để lạc
            else if (auto r = defend(io, at)) return *r;
            // Người đi liên tục: chỉ đổi đích khi đã đi thêm một quãng, để không gửi gói đi bộ mỗi nhịp.
            auto& last = run_->work.station;
            if (!last || apart(*last, at) > kEscortFar / 2) last = at;
            if (apart(here, at) <= kEscortFar && !moving_) return halt(io);
            return walk(io, *last, tolerance(), "escort").value_or(TickResult::idle);
        }
        run_->work.station.reset();
        return search(io, {t.at, t.to}, {}, t.name);
    }
    TickResult ordered(GameIo& io, const CampTask& t, const std::string& progress) {
        const auto n = military_camp_count(progress);
        if (!n || n->first < 0 || std::size_t(n->first) >= t.triggers.size()) return stuck("chờ bảng tiến độ của server");
        auto& work = run_->work;
        for (const auto& s : visible(io, t.triggers.front(), false)) work.known[s.name] = s.at;
        const auto index = std::size_t(n->first);
        const auto& next = t.triggers[index];
        if (const auto at = work.known.find(next.name); at != work.known.end()) return open_at(io, next, at->second, SIZE_MAX);
        if (t.spots.size() == t.triggers.size()) return open_at(io, next, t.spots[index], SIZE_MAX);
        return search(io, t.spots, seat(io), next.name);
    }
    TickResult guess(GameIo& io, const CampTask& t, const std::string& progress) {
        if (auto r = walk(io, t.at, tolerance(), "guess")) return *r;
        if (auto r = defend(io, t.at)) return *r;
        if (const auto r = halt(io); r != TickResult::idle) return r;
        const auto g = military_camp_guess(progress);
        if (!g || g->who != io.view.server_state->character.role.text(2)) return TickResult::idle;
        return converse(io, {t.npc, t.at, kAccept, false});
    }
    // Khung nhập số tới: trả lời ngay, vẫn trong ý định đang mở.
    TickResult answer_box(GameIo& io) {
        const auto id = *std::exchange(box_, std::nullopt);
        const auto at = run_->board.tasks.find(run_->work.task);
        const auto g = at == run_->board.tasks.end() ? std::nullopt : military_camp_guess(at->second);
        if (!g) return TickResult::working;
        const auto number = std::to_string((g->from + g->to) / 2);
        const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.answer(id, 1, true, std::u32string(number.begin(), number.end()));
        if (packet && io.send(packet->command, packet->body)) std::cout << "military_camp=GUESS number=" << number << " from=" << g->from << " to=" << g->to << "\n" << std::flush;
        return TickResult::working;
    }
    // Người khác đang đứng ở chỗ at; 0 là không có ai.
    [[nodiscard]] static std::int64_t holder(const GameIo& io, contracts::Point at) {
        for (const auto& [id, peer] : io.view.server_state->character.peers)
            if (peer && id != io.view.session.role_id && apart({int(peer->number(13)), int(peer->number(14))}, at) <= kStanding) return id;
        return 0;
    }
    void take_empty(const GameIo& io, const std::vector<Spotted>& seen) {
        for (const auto& p : seen) if (!holder(io, p.at)) { run_->work.station = p.at; run_->work.shifts = 0; return; }
    }
    TickResult together_open(GameIo& io, const CampTask& t) {
        const auto s = seat(io);
        const auto& trigger = t.triggers.front();
        const int want = std::min(s.people, int(t.triggers.size()));
        auto& work = run_->work;
        if (!work.station) {
            const auto seen = visible(io, trigger, false);
            if (seen.size() < t.triggers.size()) {
                // Đứng giữa các chỗ mới thấy hết: ai cũng phải xếp cùng một danh sách.
                contracts::Point middle;
                for (const auto& p : t.spots) { middle.x += p.x / int(t.spots.size()); middle.y += p.y / int(t.spots.size()); }
                const auto centre = *std::min_element(t.spots.begin(), t.spots.end(), [&](auto a, auto b) { return apart(a, middle) < apart(b, middle); });
                if (auto r = walk(io, centre, tolerance(), "look")) return *r;
                return stuck("chưa thấy đủ cơ quan " + trigger.name);
            }
            work.station = seen[std::size_t(s.rank % want)].at;   // người thừa cũng bấm, đỡ một người vừa ngã
            work.station_at = io.now_ms;
            if (holder(io, *work.station)) take_empty(io, seen);
        } else if (io.now_ms >= work.station_at + kStationMs) {
            // Chưa xong: có người giữ cùng cơ quan với mình thì một trong hai sang chỗ chưa ai đứng. Lần sau nữa vẫn vậy thì người kia không đổi chỗ: mình đổi.
            work.station_at = io.now_ms;
            if (const auto other = holder(io, *work.station); other && (other < io.view.session.role_id || ++work.shifts >= 2)) take_empty(io, visible(io, trigger, false));
        }
        for (const auto& p : visible(io, trigger, false)) if (p.at.x == work.station->x && p.at.y == work.station->y) return press_at(io, p, trigger.collect_ms, SIZE_MAX);
        if (auto r = walk(io, *work.station, tolerance(), "station")) return *r;
        work.station.reset();
        return TickResult::working;
    }
    TickResult protect(GameIo& io, const CampTask& t, const std::string& progress) {
        auto& work = run_->work;
        const auto s = seat(io);
        const auto n = military_camp_count(progress);
        if (n) { if (n->first < work.count) work.opened.clear(); work.count = n->first; }   // nổ rồi: đóng lại hết
        const auto fires = visible(io, t.fire);
        if (!fires.empty()) {
            const auto here = ServerTrip::position(io);
            const auto cost = [&](std::size_t i) { return apart(here, fires[i].at) + (int(i) % s.people == s.rank ? 0 : kNotMine); };
            std::size_t best = 0;
            for (std::size_t i = 1; i < fires.size(); ++i) if (cost(i) < cost(best)) best = i;
            return press_at(io, fires[best], t.fire.collect_ms, SIZE_MAX);
        }
        if (work.opened.size() >= t.triggers.size()) work.opened.clear();   // mình mở đủ mà bảng chưa đủ: có lần nổ không kịp thấy
        for (const bool own : {true, false}) for (std::size_t i = 0; i < t.triggers.size(); ++i)
            if ((int(i) % s.people == s.rank) == own && !work.opened.contains(i)) return open_at(io, t.triggers[i], t.spots[i], i);
        return TickResult::idle;
    }

    // ----- Nói chuyện với NPC trong phó bản -----
    TickResult converse(GameIo& io, Talk what) {
        if (io.now_ms < talk_after_) return TickResult::idle;
        talk_ = std::move(what);
        return talk(io);
    }
    TickResult talk(GameIo& io) {
        const auto t = *talk_;
        note_pick();
        switch (trip_.converse(io, t.npc, t.at, t.path, tolerance() + kSight)) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::unseen:
                talk_.reset();
                if (t.leaving) ++run_->leave_fails;
                return stuck("chưa thấy NPC " + std::to_string(t.npc));
            case ServerTrip::Talk::refused:
            case ServerTrip::Talk::silent: break;   // hội thoại này không có câu trả lời: chưa thấy bảng đổi là chưa được
        }
        ++(t.leaving ? run_->leave_fails : run_->work.refusals);
        talk_.reset();
        talk_after_ = io.now_ms + ms("reply_ms");
        return TickResult::idle;
    }
    // Đã thua: ra bằng NPC trong phó bản. nullopt: không ra được, chơi tiếp.
    std::optional<TickResult> leave(GameIo& io) {
        const auto& e = *run_->event;
        if (e.leave.empty() || run_->leave_fails >= kLeaveTries || !run_->paths || !run_->paths->next(ServerTrip::position(io), e.leave_at)) return {};
        reason_ = "đã thua lượt này, đang ra";
        if (auto r = walk(io, e.leave_at, tolerance(), "leave")) return r;
        if (const auto r = halt(io); r != TickResult::idle) return r;
        return converse(io, {e.leave_npc, e.leave_at, e.leave, true});
    }
    TickResult fallen(GameIo& io) {
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }   // lệnh đi đóng xong mới bấm hồi sinh
        press_.reset(); box_.reset(); mob_.reset();
        if (!touch_.drop(io, "role died")) return broken("nhật ký không nhận kết quả");
        if (talk_) {
            if (!trip_.expire(io)) return broken(trip_.broken());
            if (trip_.pending()) return TickResult::working;
            trip_.reset_talk();
            talk_.reset();
        }
        if (const auto r = rest(io); r != TickResult::idle) return r;
        while (!downs_.empty() && io.now_ms - downs_.front() >= kHourMs) downs_.pop_front();
        if (!config_->flag("revive") || std::int64_t(downs_.size()) > config_->integer("revive_per_hour")) {
            lose(io, "dead");
            return stuck("ngã quá nhiều trong Quân doanh, nằm chờ");
        }
        reason_ = "đã ngã, hồi sinh trong Quân doanh";
        return trip_.revive(io) ? TickResult::working : TickResult::idle;
    }

    // ----- Lập đội -----
    void drop(std::uint64_t now) {
        ports_.squad.leave();
        trip_.reset_talk();
        outing_ = {};
        if (const auto until = meeting_now(now)) skip_until_ = until;
    }
    TickResult disband(const GameIo& io, const std::string& why, bool miss = true) {
        if (miss) ++misses_;
        std::cout << "military_camp=DISBAND reason=" << why << " size=" << outing_.members.size() << " misses=" << misses_ << "\n" << std::flush;
        drop(io.now_ms);
        reason_ = "thôi chuyến này: " + why;
        return TickResult::idle;
    }
    TickResult short_of(const GameIo& io, const std::string& why, std::size_t have) {
        const auto r = disband(io, why);
        reason_ = "thôi chuyến này: chưa đủ người, " + headcount(have);
        return r;
    }
    // Đi tới chỗ hẹn; nullopt là đang đứng đó.
    std::optional<TickResult> go_meeting(GameIo& io) {
        if (ServerTrip::here(io) == def_->gate_map && apart(ServerTrip::position(io), def_->gate) <= tolerance()) return {};
        if (!ports_.mover.go({def_->gate_map, def_->gate, 0, "military_camp meet"})) return disband(io, "không tới được chỗ hẹn: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }
    TickResult gather(GameIo& io, std::uint64_t until) {
        if (!outing_.gathering) {
            outing_ = {};
            outing_.gathering = true;
            outing_.until = until;
            std::cout << "military_camp=SEEK until=" << until << "\n" << std::flush;
        }
        reason_ = "đang lập đội đi Quân doanh, " + headcount(1);
        if (auto r = go_meeting(io)) return *r;
        SquadGoal goal{ServerTrip::here(io), ServerTrip::position(io), def_->min_level, INT_MAX, need(), outing_.until, id_};
        goal.title = "Quân doanh";
        goal.leave_server_ms = trip_.server_at(io.now_ms, outing_.until);
        if (!ports_.squad.gather(goal)) return disband(io, "không gom được đội: " + ports_.squad.status().reason);
        (void)ports_.squad.tick(io);
        reason_ = ServerTrip::with_squad(std::move(reason_), ports_.squad);
        return TickResult::working;
    }
    TickResult together(GameIo& io, const SquadView& squad) {
        const auto now = io.now_ms;
        std::set<std::int64_t> members;
        std::vector<int> levels;
        for (const auto& m : squad.members) { members.insert(m.role); levels.push_back(m.level); }
        const auto lead = squad.leader ? io.view.session.role_id : io.view.server_state->team.leader();
        if (members != outing_.members || lead != outing_.leader) {
            outing_.members = std::move(members);
            outing_.leader = lead;
            outing_.steady_since = now;
            outing_.asked = 0;
        }
        if (!outing_.formed) {
            if (!squad.complete) {
                reason_ = "đang lập đội đi Quân doanh, " + headcount(squad.members.size());
                if (now >= outing_.until) return short_of(io, "not-enough-people", squad.members.size());
                if (auto r = go_meeting(io)) return *r;
                (void)ports_.squad.tick(io);
                reason_ = ServerTrip::with_squad(std::move(reason_), ports_.squad);
                return TickResult::working;
            }
            outing_.formed = true;
            outing_.wait_until = now + ms("military_camp_party_wait_ms");
            std::cout << "military_camp=SQUAD size=" << squad.members.size() << " leader=" << int(squad.leader) << "\n" << std::flush;
        }
        if (int(squad.members.size()) < need()) return short_of(io, "too-few", squad.members.size());
        if (now >= outing_.wait_until) return disband(io, "nobody-starts");
        if (auto r = go_meeting(io)) return *r;
        if (!squad.leader) { reason_ = "chờ đội trưởng xin vào Quân doanh"; return TickResult::idle; }
        if (now < outing_.steady_since + ms("reply_ms")) { reason_ = "đội vừa đổi người, chờ chắc không ai rời"; return TickResult::idle; }
        if (!std::all_of(squad.members.begin(), squad.members.end(), [&](const auto& m) { return m.map == ServerTrip::here(io); })) {
            reason_ = "chờ đồng đội tới chỗ hẹn";
            return TickResult::idle;
        }
        return ask(io, {military_camp_level(levels), rate(), int(squad.members.size())});
    }
    TickResult ask(GameIo& io, const CampTeam& team) {
        const auto order = choices(int(role(io, 5)), team);
        if (outing_.asked >= order.size()) return disband(io, order.empty() ? "too-strong" : "refused");
        const auto& event = def_->events[std::size_t(order[outing_.asked])];
        reason_ = "đang xin vào " + event.name;
        const bool fresh = !trip_.pending() && !talk_;
        if (fresh) { talk_ = Talk{def_->gate_npc, def_->gate, event.selections, false}; std::cout << "military_camp=ASK event=" << event.name << "\n" << std::flush; }
        switch (trip_.converse(io, talk_->npc, talk_->at, talk_->path, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen: reason_ = "chờ thấy NPC Quân doanh"; return TickResult::idle;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused:   // thường vì có người hết lượt: xin cái kế
                std::cout << "military_camp=REFUSED text=" << trip_.text() << "\n" << std::flush;
                talk_.reset();
                ++outing_.asked;
                return outing_.asked < order.size() ? TickResult::working : disband(io, "refused");
            case ServerTrip::Talk::silent: break;
        }
        talk_.reset();
        return disband(io, "npc-silent");
    }

    // Bị ra ngoài mà phó bản còn mở: chọn lại đúng phó bản đó là vào tiếp, không cần đủ đội, không mất lượt.
    TickResult come_back(GameIo& io, const CampEvent& event) {
        const auto gone = [&](const std::string& why) {
            std::cout << "military_camp=GONE reason=" << why << "\n" << std::flush;
            unfinished_.reset(); returning_.reset();
            drop(io.now_ms);
            reason_ = "không vào lại được " + event.name;
            return TickResult::idle;
        };
        if (!returning_) {
            returning_ = io.now_ms;
            std::cout << "military_camp=RETURN event=" << event.name << "\n" << std::flush;
        }
        reason_ = "quay lại " + event.name + " đang đi dở";
        if (!trip_.pending() && !(ServerTrip::here(io) == def_->gate_map && apart(ServerTrip::position(io), def_->gate) <= tolerance())) {
            if (!ports_.mover.go({def_->gate_map, def_->gate, 0, "military_camp return"})) return gone("no-way: " + ports_.mover.status().reason);
            moving_ = true;
            return drive_mover(io);
        }
        if (!returned_at_) returned_at_ = io.now_ms;
        switch (trip_.converse(io, def_->gate_npc, def_->gate, event.selections, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::unseen: return io.now_ms < *returned_at_ + ms("military_camp_party_wait_ms") ? TickResult::idle : gone("npc-unseen");
            case ServerTrip::Talk::refused: return gone("refused: " + trip_.text());
            case ServerTrip::Talk::silent: break;
        }
        return gone("npc-silent");
    }

public:
    MilitaryCamp(std::shared_ptr<const contracts::GameData> data, MilitaryCampPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->military_camp();
        if (!def_) bad_data_ = "config server không có Quân doanh";
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config);
        if (config_) trip_.configure(ms("reply_ms"));
        skip_until_.reset();
    }
    void set_active(bool active) override { active_ = active; }
    // Trong lượt là đang săn, để Sống sót ăn và uống như lúc train.
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (failed_ || !config_) return false;
        if (run_ || trip_.moving() || to_return(io.now_ms)) return true;
        return blocked(io).empty() && (outing_.gathering || outing_.formed || meeting_until(io.now_ms));
    }
    // Tắt công tắc thì không hẹn ai: bộ não hỏi cả hoạt động không được xếp hạng. Lượt đang chơi thì chơi nốt.
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io) && (run_ || trip_.moving() || config_->flag("activity_military_camp")); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || trip_.moving() || trip_.pending() || touch_.pending() || moving_ || (hunting_ && ports_.hunter.status().busy) || ports_.squad.status().busy ||
                             (!active_ && (outing_.gathering || outing_.formed))), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) return broken("chưa nhận config hành vi (set_behavior_config)");
        if (!def_ || !io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (trip_.moving()) {
            if (hunting_) ports_.hunter.stop();
            if (moving_) { ports_.mover.cancel(); moving_ = false; }
            if (!touch_.drop(io, "server moves role")) return broken("nhật ký không nhận kết quả");
        }
        if (auto r = trip_.answer(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) return play(io);
        if (hunting_) return rest(io);
        if (touch_.pending() && !touch_.drop(io, "left the camp")) return broken("nhật ký không nhận kết quả");
        if (moving_) {
            if (!active_) ports_.mover.cancel();
            return drive_mover(io);
        }
        if (!trip_.pending() && ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        const auto squad = ports_.squad.view(io);
        const auto* back = active_ ? to_return(io.now_ms) : nullptr;
        if (!back) { returning_.reset(); returned_at_.reset(); }
        if (trip_.pending()) {   // chờ NPC: không đợi decision_ms
            if (back) return come_back(io, *back);
            if (active_ && outing_.formed && squad.in_team) return together(io, squad);
            if (!trip_.expire(io)) return broken(trip_.broken());
            return TickResult::working;
        }
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_ || !outing_.formed) talk_.reset();
        if (!active_) {
            if (outing_.gathering || outing_.formed) return disband(io, "switched-off", false);
            return TickResult::idle;
        }
        if (role(io, 16) <= 0) { reason_ = "đang ngã"; return TickResult::idle; }
        if (back) return come_back(io, *back);
        if (auto why = blocked(io); !why.empty()) {
            if (outing_.gathering || outing_.formed) (void)disband(io, why);
            reason_ = std::move(why);
            return TickResult::idle;
        }
        if (squad.gave_seat && (outing_.gathering || outing_.formed)) {
            (void)disband(io, "gave-seat", false);
            reason_ = "đã nhường chỗ cho người chơi xin vào, thôi chuyến này";
            return TickResult::idle;
        }
        if (squad.in_team && !outing_.gathering && !outing_.formed) { reason_ = "chờ rời đội cũ"; (void)ports_.squad.tick(io); return TickResult::idle; }
        if (squad.in_team) return together(io, squad);
        if (outing_.formed) return disband(io, "team-gone");
        const auto until = meeting_until(io.now_ms);
        if (outing_.gathering && io.now_ms >= outing_.until) return short_of(io, "not-enough-people", 1);
        if (!until) { reason_ = "chờ giờ hẹn"; return TickResult::idle; }
        return gather(io, *until);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        // Ngoài lượt chỉ nhận lần đưa vào phó bản: đi NPC, qua cổng, hồi sinh về thành có Mover và Sống sót trả lời.
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || event_at(map); });
        touch_.observe(frame, ev, io);
        if (const auto at = trip_.server_ms(now)) {
            const auto week = military_camp_week(at), day = at / ServerTrip::kDayMs;
            if (week_no_ >= 0 && week != week_no_) record_.completed = 0;
            if (day_ >= 0 && day != day_) record_.rounds = misses_ = 0;
            week_no_ = week;
            day_ = day;
        }
        const auto* inside = event_at(ServerTrip::here(io));
        if (seen == ServerTrip::Seen::arrived || (!trip_.moving() && io.view.fresh_for(io.view.session))) {
            if (run_ && inside != run_->event) finish(io);
            if (inside && !run_) { talk_.reset(); begin(io, *inside, seen == ServerTrip::Seen::arrived && !(unfinished_ && unfinished_->map == inside->map)); }   // vào lại, hoặc bật bot lên thấy mình ở trong: không đếm lượt
        }
        if (run_) {
            for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run_->exp += value;
            if (inside) watch(frame, ev, io);
            const bool down = role(io, 16) <= 0;
            if (down && !run_->down) {
                ++run_->downs;
                downs_.push_back(now);
                std::cout << "military_camp=DOWN count=" << run_->downs << "\n" << std::flush;
            }
            run_->down = down;
            return;
        }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn.
        if (now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_military_camp")) return;
        const auto why = to_return(now) ? std::string{} : blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            std::cout << "military_camp=SKIP reason=" << (why.empty() ? "chờ giờ hẹn" : why) << "\n" << std::flush;   // hết bị chặn cũng ghi, để dashboard không giữ lý do cũ
        }
        if (!why.empty()) reason_ = why;
        else if (!outing_.gathering && !outing_.formed && !meeting_until(now)) reason_ = "chờ giờ hẹn";
    }
    void watch(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) {
        auto& run = *run_;
        if (frame.command == 50002 && ev.profile.tip && run.stage >= 0) {
            const auto& doors = run.event->stages[std::size_t(run.stage)].barriers;
            for (std::size_t i = 0; i < doors.size(); ++i) {   // câu của MilitaryCamp_Script_Main.CreateStageTriggers, CreateBarrier
                if (ev.profile.tip->find("đã khai mở " + doors[i].key.name + ".") != std::string::npos) set_door(i, true);
                if (ev.profile.tip->starts_with(doors[i].name + " chưa mở")) set_door(i, false);
            }
        }
        if (frame.command == 50060 && ev.profile.row && talk_ && trip_.pending()) box_ = ktmcore::state::Entity(*ev.profile.row).number(1);
        if (frame.command == 50061 && ev.activity.board) {
            const auto told = run.told;
            note_pick();
            read_board(*ev.activity.board, io.now_ms);
            // Hội thoại do C# dựng không có câu trả lời: bảng đổi mới là câu trả lời.
            if (run.told != told && talk_ && !talk_->leaving) {
                if (!trip_.settle(io.finish, "server board changed")) fail(trip_.broken());
                talk_.reset(); box_.reset();
            }
        }
        if (run.stage < 0) return;
        // Trùm, quái rơi đồ mất máu, hay mình được thêm món của nhiệm vụ cũng là tiến triển.
        std::set<int> watched;
        std::int64_t goods = 0;
        for (const auto& [index, text] : run.board.tasks) {
            const auto& t = tasks()[std::size_t(index)];
            for (const auto& f : t.foes) if (f.boss) watched.insert(f.monster);
            if (t.drop) watched.insert(t.drop);
            for (const auto& [item, count] : t.items) goods += in_bag(io, item);
        }
        if (goods > run.goods) progressed(io.now_ms);
        run.goods = goods;
        if (!watched.empty()) for (const auto& [actor, m] : io.view.server_state->population.monsters) {
            if (!m || !watched.contains(int(m->number(11)))) continue;
            const auto [low, fresh] = run.hp.try_emplace(actor, m->number(9));
            if (!fresh && m->number(9) < low->second) { low->second = m->number(9); run.moved_at = io.now_ms; }
        }
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        touch_.interrupted(finish);
        if (run_) ports_.mover.avoid(run_->event->map, {});
        run_.reset();
        outing_ = {};
        talk_.reset(); press_.reset(); box_.reset(); mob_.reset();
        moving_ = hunting_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        std::ostringstream out;
        out << "2 " << week_no_ << " " << record_.completed << " " << day_ << " " << record_.rounds << " " << misses_ << " " << (unfinished_ ? unfinished_->map : 0) << " "
            << (unfinished_ ? unfinished_->until : 0) << " " << record_.lost.size();
        for (const auto& [map, power] : record_.lost) out << " " << map << " " << std::int64_t(power);
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        constexpr std::size_t kMost = 100;
        std::istringstream in(saved);
        int version = 0, completed = 0, rounds = 0, misses = 0;
        std::int64_t week = -1, day = -1;
        Unfinished open;
        std::size_t count = 0;
        std::map<int, double> lost;
        std::string more;
        if (!(in >> version >> week >> completed >> day >> rounds >> misses >> open.map >> open.until >> count) || version != 2 || week < 0 || completed < 0 || day < 0 || rounds < 0 || misses < 0 ||
            open.map < 0 || count > kMost) return false;
        for (std::size_t i = 0; i < count; ++i) { int map = 0; std::int64_t power = 0; if (!(in >> map >> power) || map <= 0 || power < 0) return false; lost[map] = double(power); }
        if (in >> more) return false;
        if (day_ < 0) { week_no_ = week; day_ = day; }   // gói nhịp tim tới sau sẽ tự sang tuần, sang ngày
        if (week_no_ == week) record_.completed += completed;
        if (day_ == day) { record_.rounds += rounds; misses_ += misses; }
        record_.lost.merge(lost);
        if (open.map && (!unfinished_ || unfinished_->map == open.map)) unfinished_ = open;   // đã thấy mình ở trong trước khi nhớ lại: giờ cũ mới đúng
        std::cout << "military_camp=RECALL " << memory() << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_military_camp(std::shared_ptr<const ktmbot::contracts::GameData> data, MilitaryCampPorts ports) {
    return std::make_unique<MilitaryCamp>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
