// make_duelist: đánh người và quái phe kia trong trận do server mở (KiemTheMobile#390, #391; AGENTS.md mục "Đánh người"). Mọi gói ra chiêu ở đây đi
// qua strike(), và strike() hỏi may_strike bằng trạng thái server của chính nhịp đó. Không có đường gửi nào khác.
#include "contract/duel.hpp"
#include "attack_choice.hpp"
#include "skill_meter.hpp"
#include "terrain.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace ktmbot::gameplay::combat {
Strike may_strike(const std::optional<DuelGoal>& goal, bool event_open, const DuelSelf& self, const DuelTarget& target, std::uint64_t now_ms) {
    if (!goal || goal->event <= 0 || goal->map <= 0 || goal->until_ms > now_ms + kDuelLeaseMs) return Strike::no_permit;
    if (now_ms >= goal->until_ms) return Strike::expired;
    if (!event_open) return Strike::event_closed;
    if (self.map != goal->map) return Strike::wrong_map;
    if (self.mode != kBattleMode || !self.camp || *self.camp == kNoCamp) return Strike::not_in_battle;
    if (!self.alive) return Strike::down;
    if (!target.alive || target.id == 0 || target.id == self.role) return Strike::target_down;
    if (!target.camp || *target.camp == kNoCamp || (target.person && target.mode != kBattleMode)) return Strike::target_not_in_battle;
    return *target.camp == *self.camp ? Strike::same_side : Strike::yes;
}
bool peace_due(const DuelSelf& self, bool event_open, int event_map) {
    return self.mode == kBattleMode && self.alive && (!event_open || self.map != event_map);
}

namespace {
constexpr std::uint64_t kPeaceSettleMs = 5000;   // server đặt lại chế độ mỗi 5 giây trong trận: chờ qua một lần rồi mới coi là quên trả
constexpr std::uint64_t kAvoidMs = 5000;         // đối tượng không tới được hoặc server từ chối: chọn người khác chừng này
constexpr std::uint64_t kRestMs = 10000;         // không ra đòn vào nó quá chừng này: đo lại từ đầu (như Hunter)
constexpr float kSamePlace = 100;                // cách nhau dưới chừng này coi là ngang nhau: đánh người trước quái
constexpr int kAccepted = 19;                    // UseSkillResult.Success

const char* name_of(Strike s) {
    static constexpr const char* names[] = {"yes", "no_permit", "expired", "event_closed", "wrong_map", "not_in_battle",
                                            "down", "target_down", "target_not_in_battle", "same_side"};
    return names[int(s)];
}
std::optional<int> tag(const ktmcore::state::Entity& e, int key) {
    const auto* n = wire::get<std::int64_t>(e.fields, key);
    return n ? std::optional<int>(int(*n)) : std::nullopt;
}

class BasicDuelist final : public Duelist {
    struct Foe { DuelTarget who; geo::Position at; std::int64_t hp = 0; int code = 0; };
    struct Pending {
        contracts::ProtocolRequest request;
        bool peace = false;
        int skill = 0;
        Foe foe;
        std::optional<std::int64_t> ack;
        std::uint64_t ack_at = 0;
    };
    Mover& mover_;
    Rider* rider_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<DuelGoal> goal_;
    std::map<int, int> events_;                       // 50063: sự kiện -> State gần nhất
    std::optional<Pending> pending_;
    bool chasing_ = false, failed_ = false;
    std::uint64_t now_ = 0, next_ = 0, attacked_at_ = 0, sequence_ = 0;
    std::map<int, HuntCooldown> cooldowns_;
    std::map<int, std::uint64_t> cast_at_, skip_until_;
    std::map<std::int64_t, std::uint64_t> avoid_;
    // Thước đo riêng của trận (hunt_skill_order = measured): máu đối tượng mất từ lúc ra một đòn tới lúc ra đòn kế. Trận mới mở thì đo lại, vì đồ có thể đã đổi.
    struct Shot { int skill = 0; std::int64_t actor = 0, damage = 0; bool landed = false; };
    std::optional<Shot> shot_;
    SkillMeter meter_;
    std::vector<int> order_;
    // Quái đang đánh và quái đã bỏ vì hạ quá lâu (#436, AGENTS.md "Bỏ mục tiêu quá sức"). Máu là máu server báo, gồm cả đòn của đồng đội.
    struct Trial { std::uint64_t from = 0, last = 0; std::int64_t hp = 0; };
    std::map<std::int64_t, Trial> trials_;
    std::map<std::int64_t, std::uint64_t> dropped_;
    std::int64_t target_ = 0;
    int target_code_ = 0;
    // Đếm cho Duelist::tally từ lúc trận mở (KiemTheMobile#466). Trong một trận hoạt động gọi stop nhiều lần (ngã, đi giao thư, nhặt đồ) nên không đếm lại
    // theo phép đánh; về 0 khi server báo trận mở, khi đổi trận và khi đổi map.
    std::map<int, std::set<std::int64_t>> given_up_, killed_;
    std::pair<int, int> counted_{};                   // sự kiện và map của các số trên
    std::string reason_ = "not in a battle", held_;
    std::map<int, Terrain> grids_;
    // Về hòa bình: chỉ khi chính phiên này đã thấy chế độ chiến trường ở map trận.
    bool fought_ = false;
    std::uint64_t due_since_ = 0, peace_at_ = 0;
    int peace_tries_ = 0, peace_map_ = 0;

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] bool open(int event) const { const auto it = events_.find(event); return it != events_.end() && it->second == 1; }
    // Loại map server dùng cho Tống Kim và thi đấu môn phái (MapType trong MapConfig.xml).
    [[nodiscard]] bool arena(int map) const {
        const auto* m = data_->map(map);
        return m && (m->type == "battle" || m->type == "factionbattle");
    }
    static DuelSelf self(const GameIo& io) {
        const auto& role = io.view.server_state->character.role;
        return {io.view.session.role_id, int(role.number(12)), tag(role, 10), tag(role, 51), role.number(16) > 0};
    }
    [[nodiscard]] static geo::Position here(const GameIo& io) {
        const auto& role = io.view.server_state->character.role;
        return {float(role.number(13)), float(role.number(14))};
    }
    [[nodiscard]] static std::vector<Foe> around(const GameIo& io) {
        const auto& world = *io.view.server_state;
        std::vector<Foe> out;
        for (const auto& [id, peer] : world.character.peers) {
            if (!peer || peer->fields.empty()) continue;
            out.push_back({{id, true, tag(*peer, 10), tag(*peer, 51), peer->number(16) > 0},
                           {float(peer->number(13)), float(peer->number(14))}, peer->number(16), 0});
        }
        for (const auto& [id, mob] : world.population.monsters) {
            if (!mob || mob->number(1) != id) continue;
            out.push_back({{id, false, {}, tag(*mob, 12), mob->number(9) > 0},
                           {float(mob->number(6)), float(mob->number(7))}, mob->number(9), int(mob->number(11))});
        }
        return out;
    }
    const Terrain* grid(int map) {
        if (const auto it = grids_.find(map); it != grids_.end()) return &it->second;
        const auto* info = data_->map(map);
        if (!info || !Terrain::usable(*info)) return nullptr;
        return &grids_.emplace(map, Terrain(*info)).first->second;
    }
    void forget_tally() { given_up_.clear(); killed_.clear(); dropped_.clear(); }
    void hold(const std::string& why) {
        reason_ = why;
        if (held_ == why) return;
        held_ = why;
        std::cout << "duel=HOLD reason=" << why << "\n" << std::flush;
    }
    // Đòn trước đã hết phần của nó: ghi vào thước đo. Đối tượng đã mất mà chưa thấy máu nào thì không biết trúng hay hụt, bỏ.
    void learn(const GameIo& io) {
        if (!shot_) return;
        const auto s = *std::exchange(shot_, std::nullopt);
        if (!s.landed) return;
        if (!s.damage) {
            const auto all = around(io);
            if (std::ranges::none_of(all, [&](const Foe& f) { return f.who.id == s.actor && f.hp > 0; })) return;
        }
        meter_.record(s.skill, s.actor, s.damage);
    }
    void log_order(const std::vector<int>& order) {
        if (!meter_.changed() || order == order_ || config_->choice("hunt_skill_order") != "measured") return;
        order_ = order;
        std::cout << "duel=ORDER skills=";
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto average = meter_.average(order[i]);
            std::cout << (i ? "," : "") << order[i] << ":" << (average ? std::to_string(*average) : "-");   // "-": chưa đo đủ
        }
        std::cout << "\n" << std::flush;
    }
    void revoke(const char* why) {
        if (!goal_) return;
        std::cout << "duel=CLOSED reason=" << why << "\n" << std::flush;
        goal_.reset(); target_ = 0; held_.clear(); reason_ = why;
    }
    // Thôi đuổi: dừng chân tại chỗ. true: đã dừng hẳn.
    bool stand(GameIo& io) {
        if (!chasing_) return true;
        mover_.cancel();
        if (mover_.tick(io) == TickResult::failed) { reason_ = mover_.status().reason; failed_ = true; }
        chasing_ = mover_.status().busy || mover_.walking();
        return !chasing_;
    }
    TickResult walk(GameIo& io, geo::Position to, const std::string& why) {
        const MoveGoal goal{goal_->map, {int(to.x), int(to.y)}, int(config_->integer("arrival_tolerance")), why};
        if (!mover_.go(goal)) return TickResult::idle;
        chasing_ = true;
        const auto r = mover_.tick(io);
        if (r == TickResult::failed) { failed_ = true; reason_ = mover_.status().reason; }
        return r == TickResult::idle ? TickResult::working : r;
    }
    std::string intent(const GameIo& io, const char* action) {
        return "duel-" + std::to_string(io.view.session.lease_epoch) + "-" + std::to_string(io.view.session.connection_generation) + "-" +
               std::to_string(++sequence_) + "-" + action;
    }
    [[nodiscard]] std::uint64_t gap(const ktmcore::state::Entity& role, int skill) const {
        const auto attack = role.number(48), cast = role.number(55);
        const auto* def = data_->skill(skill);
        return attack_gap_ms(def ? (def->physical ? attack : cast) : std::min(attack, cast));
    }
    bool ready(const ktmcore::state::Entity& role, const Candidate& c) {
        if (attacked_at_ && now_ < attacked_at_ + gap(role, c.id)) return false;
        auto& cd = cooldowns_[c.id];
        if (const auto at = cast_at_.find(c.id); at != cast_at_.end() && cd.waiting() &&
            now_ - at->second > std::max<std::uint64_t>(std::uint64_t(c.learned.cooldown), ms("reply_ms"))) cd.give_up_update();
        return cd.ready(c.id, c.learned.start, c.learned.cooldown, now_);
    }
    // Đóng gói đang chờ. true: còn phải chờ.
    bool settle_pending(GameIo& io) {
        if (!pending_) return false;
        auto& p = *pending_;
        const bool same = contracts::same_authority(p.request.session, io.view.session);
        const auto close = [&](contracts::RequestPhase phase, const std::string& receipt) {
            if (!io.finish({p.request, phase, true, true}, io.view.session, receipt, false)) { failed_ = true; reason_ = "duel journal refused a receipt"; }
            pending_.reset();
        };
        if (p.peace) {
            const auto me = self(io);
            if (same && me.mode && *me.mode != kBattleMode) { close(contracts::RequestPhase::confirmed, "server pk-mode=" + std::to_string(*me.mode)); return false; }
        } else if (same && p.ack) {
            const auto& role = io.view.server_state->character.role;
            if (*p.ack == kAccepted) {
                attacked_at_ = p.ack_at; cast_at_[p.skill] = p.ack_at;
                if (shot_) shot_->landed = true;
                cooldowns_[p.skill].sent(p.ack_at, gap(role, p.skill));
                close(contracts::RequestPhase::confirmed, "server cast accepted;target=" + std::to_string(p.foe.who.id));
            } else {
                const auto code = *p.ack;
                shot_.reset();
                if (HuntReceipt::skill_denial(code)) skip_until_[p.skill] = now_ + ms("reply_ms");
                else if (code == 2 || code == 7) avoid_[p.foe.who.id] = now_ + kAvoidMs;
                next_ = now_ + basic_attack_action_gap_ms();
                std::cout << "duel=REFUSED skill=" << p.skill << " target=" << p.foe.who.id << " ack=" << code << "\n" << std::flush;
                close(contracts::RequestPhase::rejected, "server cast rejected;ack=" + std::to_string(code));
            }
            return false;
        }
        if (now_ < p.request.deadline_monotonic_ms) return true;
        (void)io.finish({p.request, contracts::RequestPhase::indeterminate, false, false}, io.view.session, "no reply before deadline", false);
        pending_.reset();
        return true;   // bộ não đối chiếu ở cuối nhịp này
    }
    // Đường duy nhất gửi chiêu. Hỏi lại may_strike với đúng đối tượng, đúng nhịp này.
    TickResult strike(GameIo& io, const Foe& foe, const Candidate& c, const CastContext& ctx) {
        const auto me = self(io);
        const auto verdict = may_strike(goal_, goal_ && open(goal_->event), me, foe.who, now_);
        if (verdict != Strike::yes) { hold(name_of(verdict)); return TickResult::idle; }
        const auto& role = io.view.server_state->character.role;
        geo::Spells book;
        geo::Skill skill;
        skill.id = c.id; skill.type = c.type; skill.weapon = c.weapon; skill.radius = c.range; skill.target = "enemy";
        skill.cost_type = 1; skill.maximum = c.max_level; skill.requirement = c.require;
        book.skills.emplace(skill.id, std::move(skill));
        std::vector<geo::Learned> learned{{c.id, c.learned.level, c.learned.bonus, 0, 0, true}};
        geo::School school;
        if (ctx.weapon_category >= 0) { school.category = ctx.weapon_category; school.equipped = true; }
        geo::CombatSkills skills{book, school, learned, true, {role.number(16), role.number(18), role.number(20)}, std::int64_t(now_)};
        // Gói ra chiêu chỉ mang mã đối tượng, người hay quái như nhau; phe đã được may_strike xét ở trên.
        const geo::Monster one{foe.who.id, foe.at, foe.hp, std::max(foe.code, 1), *foe.who.camp, 0};
        geo::Population scene{std::span<const geo::Monster>(&one, 1), {}, here(io), *me.camp, 0, false, {}};
        const auto* info = data_->map(me.map);
        auto cast = plan_cast(io.view, io.budget, scene, skills, c.id, c.range, info && info->allow_attack, io.schema, now_, now_ + ms("reply_ms"), intent(io, "cast"));
        if (!cast.command) {
            reason_ = cast.result.reason;
            avoid_[foe.who.id] = now_ + kAvoidMs;
            return TickResult::working;
        }
        auto request = cast.command->request;
        request.capability_id = "duel.cast";
        const auto before = "event=" + std::to_string(goal_->event) + ";map=" + std::to_string(me.map) + ";target=" + std::to_string(foe.who.id) +
                            ";person=" + std::to_string(foe.who.person) + ";skill=" + std::to_string(c.id);
        if (!io.start(request, before)) return TickResult::working;
        cooldowns_[c.id].launched();
        learn(io);
        shot_ = Shot{c.id, foe.who.id};
        pending_ = Pending{request, false, c.id, foe, {}, 0};
        target_ = foe.who.id; target_code_ = foe.code; held_.clear(); reason_ = "fighting";
        if (!foe.who.person) {
            auto& t = trials_[foe.who.id];
            if (!t.from || now_ > t.last + kRestMs) t = {now_, now_, foe.hp};
            t.last = now_;
        }
        if (!io.send(cast.command->packet.command, cast.command->packet.body)) { failed_ = true; reason_ = "duel send failed; no replay"; return TickResult::failed; }
        std::cout << "duel=CAST target=" << foe.who.id << " kind=" << (foe.who.person ? "person" : "monster") << " camp=" << *foe.who.camp
                  << " skill=" << c.id << " hp=" << foe.hp << "\n" << std::flush;
        return TickResult::working;
    }
    // Đo đủ hunt_probe_ms mà tính ra cả trận quá hunt_max_kill_ms thì bỏ; sắp hạ được thì đánh cho xong.
    void weigh(const Foe& f) {
        const auto it = trials_.find(f.who.id);
        if (f.who.person || dropped_.contains(f.who.id) || it == trials_.end() || now_ > it->second.last + kRestMs) return;
        const auto probe = ms("hunt_probe_ms"), limit = ms("hunt_max_kill_ms"), fought = now_ - it->second.from;
        if (fought < probe) return;
        const double rate = double(std::max<std::int64_t>(it->second.hp - f.hp, 0)) / double(fought);   // máu mỗi mili giây
        const double left = rate > 0 ? double(f.hp) / rate : std::numeric_limits<double>::infinity();
        if (left <= double(probe) || double(fought) + left <= double(limit)) return;
        given_up_[f.code].insert(f.who.id);
        std::cout << "duel=DROP target=" << f.who.id << " monster=" << f.code << " hp=" << f.hp << " rate=" << std::llround(rate * 1000) << " reason=too-long\n" << std::flush;
        dropped_[f.who.id] = now_ + limit;
        trials_.erase(it);
    }
    TickResult fight_on(GameIo& io) {
        const auto& world = *io.view.server_state;
        const auto& role = world.character.role;
        const auto me = self(io);
        // Hỏi trước bằng một đối tượng tưởng tượng của phe kia: phần của mình và của trận đã đủ chưa.
        const DuelTarget someone{-1, false, {}, me.camp ? *me.camp + 1 : 0, true};
        if (const auto v = may_strike(goal_, open(goal_->event), me, someone, now_); v != Strike::yes) {
            target_ = 0; hold(name_of(v));
            if (v == Strike::expired || v == Strike::wrong_map || v == Strike::down || v == Strike::event_closed) revoke(name_of(v));
            return stand(io) ? TickResult::idle : TickResult::working;
        }
        const auto spot = here(io);
        const geo::Position centre{float(goal_->hold.x), float(goal_->hold.y)};
        std::erase_if(avoid_, [&](const auto& e) { return now_ >= e.second; });
        const auto* field = grid(me.map);
        if (!field) { hold("map grid unavailable"); return TickResult::idle; }
        std::erase_if(dropped_, [&](const auto& e) { return now_ >= e.second; });
        // Có con nên đánh trước thì coi như không thấy quái khác; người thì vẫn xét như thường.
        const auto fits = [&](const Foe& f) {
            return may_strike(goal_, true, me, f.who, now_) == Strike::yes && !avoid_.contains(f.who.id) && field->walkable(f.at) &&
                   (goal_->leash <= 0 || (f.at - centre).length() <= float(goal_->leash));
        };
        const auto wanted = [&](const Foe& f) { return !f.who.person && std::ranges::find(goal_->prefer, f.code) != goal_->prefer.end(); };
        const Foe *best = nullptr, *spare = nullptr;   // spare: con đã bỏ, chỉ đánh lại khi không còn ai khác
        const auto foes = around(io);
        const bool siege = goal_->siege > 0;
        const bool choosy = !siege && !goal_->prefer.empty() && std::ranges::any_of(foes, [&](const Foe& f) { return wanted(f) && !dropped_.contains(f.who.id) && fits(f); });
        const auto rank = [&](const Foe& f) { return std::tuple{siege && !f.who.person, int((f.at - spot).length() / kSamePlace), !f.who.person, (f.at - spot).length()}; };
        for (const auto& f : foes) {
            if (may_strike(goal_, true, me, f.who, now_) != Strike::yes || avoid_.contains(f.who.id)) continue;
            if (siege && !f.who.person && f.code != goal_->siege) continue;
            const bool beside = siege && f.who.person && (f.at - spot).length() <= float(kSiegeGuard);
            if (goal_->leash > 0 && !beside && (f.at - centre).length() > float(goal_->leash)) continue;
            if (!field->walkable(f.at)) continue;
            if (f.who.id == target_ && !siege) weigh(f);
            if (dropped_.contains(f.who.id)) { if (!spare || rank(f) < rank(*spare)) spare = &f; continue; }
            if (f.who.id == target_ && (!siege || f.who.person)) { best = &f; break; }   // đang đánh ai thì đánh cho xong; đang phá trụ thì người tới là đổi
            if (choosy && !f.who.person && !wanted(f)) continue;
            if (!best || rank(f) < rank(*best)) best = &f;
        }
        const auto near = float(std::max<std::int64_t>(config_->integer("arrival_tolerance"), 1)) * 2;
        const bool away_from_post = (goal_->hold.x || goal_->hold.y) && (spot - centre).length() > near;
        if (!best && !away_from_post) best = spare;   // còn chỗ khác để tới thì tới đó tìm người trước
        if (!best) {
            target_ = 0; reason_ = "no opponent in sight";
            if (away_from_post) {
                if (chasing_ && mover_.walking()) return drive(io);
                return walk(io, centre, "duel hold");
            }
            return stand(io) ? TickResult::idle : TickResult::working;
        }
        const auto learned = learned_rows(world);
        if (!learned) { hold("skills unknown"); return TickResult::idle; }
        auto ctx = cast_context(*data_, *config_, world, *learned, io.view.session.role_id);
        const auto footing = rider_ ? rider_->footing(io) : Footing::ground;
        const bool mounted = footing == Footing::mounted;
        ctx.riding = footing != Footing::ground && !mounted;
        const auto order = config_->choice("hunt_skill_order") == "basic_only" ? std::vector<int>{} : faction_skills(*data_, *config_, ctx,
            [this](const std::vector<int>& ids) { return meter_.order(ids); });
        log_order(order);
        const Vitals vitals{role.number(16), role.number(18), role.number(20)};
        const float away = (best->at - spot).length();
        const bool clear = field->strikes(spot, best->at);
        const Candidate *pick = nullptr, *want = nullptr;
        bool waiting = false, closer = false;   // closer: có chiêu xếp trước còn ngoài tầm
        const auto all = attack_candidates(*data_, ctx, *learned, order);
        for (const auto& c : all) {
            if (const auto it = skip_until_.find(c.id); it != skip_until_.end() && now_ < it->second) continue;
            if (cast_shortage(*data_, c.id, c.learned.level, c.learned.bonus, vitals)) continue;
            if (!want) want = &c;
            if (!clear || away > float(c.range)) { closer = true; continue; }
            if (!ready(role, c)) { waiting = waiting || !closer; continue; }   // không đứng chờ chiêu yếu hơn hồi, lại gần cho chiêu xếp trước
            pick = &c;
            break;
        }
        if (!want) { hold("no usable skill"); return stand(io) ? TickResult::idle : TickResult::working; }
        if (pick || waiting) {
            if (!stand(io)) return TickResult::working;
            if (!pick) return TickResult::working;
            const auto* def = data_->skill(pick->id);
            if (mounted && def && def->horse_limit) { (void)rider_->dismount(io); return TickResult::working; }
            return strike(io, *best, *pick, ctx);
        }
        // Tới gần: điểm trong tầm của chiêu đầu tiên, chưa được thì tới chính chỗ đối tượng.
        const auto delta = spot - best->at;
        auto to = best->at;
        if (delta.length() > 0) {
            const auto point = best->at + delta * (float(want->range) * 0.45f / delta.length());
            if (field->walkable(point) && field->strikes(point, best->at)) to = point;
        }
        if (now_ < next_ && chasing_) return drive(io);
        next_ = now_ + ms("decision_ms");
        const auto r = walk(io, to, "duel target=" + std::to_string(best->who.id));
        if (r == TickResult::idle) { avoid_[best->who.id] = now_ + kAvoidMs; return TickResult::working; }
        return r;
    }
    TickResult drive(GameIo& io) {
        const auto r = mover_.tick(io);
        if (r == TickResult::failed) { failed_ = true; reason_ = mover_.status().reason; }
        chasing_ = mover_.status().busy || mover_.walking();
        return r == TickResult::failed ? r : TickResult::working;
    }
public:
    BasicDuelist(std::shared_ptr<const contracts::GameData> data, Ports ports) : mover_(ports.mover), rider_(ports.rider), data_(std::move(data)) {}
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    bool fight(const DuelGoal& goal) override {
        if (goal.event <= 0 || goal.map <= 0) { reason_ = "duel goal without event or map"; return false; }
        if (goal.until_ms > now_ + kDuelLeaseMs) { reason_ = "duel permit too long"; return false; }
        const bool fresh = !goal_ || goal_->event != goal.event || goal_->map != goal.map;
        goal_ = goal;
        if (counted_ != std::pair{goal.event, goal.map}) { forget_tally(); counted_ = {goal.event, goal.map}; }
        if (fresh) { held_.clear(); trials_.clear(); std::cout << "duel=OPEN event=" << goal.event << " map=" << goal.map << " why=" << goal.why << "\n" << std::flush; }
        return true;
    }
    void stop() override { revoke("stop"); target_ = 0; }
    [[nodiscard]] Tally tally(int monster) const override {
        const auto count = [&](const auto& all) { const auto it = all.find(monster); return it == all.end() ? 0 : int(it->second.size()); };
        return {count(given_up_), count(killed_)};
    }
    bool settle(GameIo& io) override {
        now_ = io.now_ms;
        if (!config_ || !data_ || failed_ || !io.view.fresh_for(io.view.session)) return false;
        const auto me = self(io);
        const bool in_arena = arena(me.map);
        if (me.mode != kBattleMode) fought_ = false;
        else if (in_arena) fought_ = true;
        if (pending_ && pending_->peace) { (void)settle_pending(io); return true; }
        // Trong trận mà chưa nghe 50063 thì để yên: chưa đủ căn cứ để nói trận đã đóng. Đánh thì vẫn không (may_strike).
        const bool still = in_arena && (events_.empty() || std::ranges::any_of(events_, [](const auto& e) { return e.second == 1; }));
        if (!fought_ || !peace_due(me, still, in_arena ? me.map : 0)) { due_since_ = 0; peace_tries_ = 0; return false; }
        if (goal_) revoke("left_battle");
        if (!due_since_) due_since_ = now_;
        if (peace_map_ != me.map) { peace_map_ = me.map; peace_tries_ = 0; }
        if (pending_) return false;                                   // đòn cuối còn chờ trả lời: tick lo nốt
        if (peace_tries_ >= kPeaceTries && now_ >= peace_at_ + kPeaceRetryMs) { reason_ = "server keeps battle mode; a town visit resets it"; return false; }
        if (now_ < due_since_ + kPeaceSettleMs || (peace_tries_ && now_ < peace_at_ + kPeaceRetryMs)) return true;
        const contracts::ProtocolRequest request{io.view.session, "duel.peace", intent(io, "peace"), now_ + ms("reply_ms"), true};
        if (!io.budget.can_dispatch(io.view) || !io.start(request, "want=0;map=" + std::to_string(me.map))) return true;
        ++peace_tries_; peace_at_ = now_;
        std::cout << "duel=PEACE try=" << peace_tries_ << " map=" << me.map << "\n" << std::flush;
        pending_ = Pending{request, true, 0, {}, {}, 0};
        const auto body = std::to_string(me.role) + ":" + std::to_string(kPeace);
        if (!io.send(151, {reinterpret_cast<const std::uint8_t*>(body.data()), body.size()})) { failed_ = true; reason_ = "duel send failed; no replay"; }
        return true;
    }
    TickResult tick(GameIo& io) override {
        now_ = io.now_ms;
        if (failed_) return TickResult::failed;
        if (!config_ || !data_ || !io.view.fresh_for(io.view.session)) return TickResult::idle;
        if (settle_pending(io)) return TickResult::working;
        if (failed_) return TickResult::failed;
        if (!goal_) return stand(io) ? TickResult::idle : TickResult::working;
        return fight_on(io);
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& event, const GameIo& io) override {
        now_ = std::max(now_, io.now_ms);
        const auto me = io.view.session.role_id;
        if (frame.command == 50063) {
            const auto row = ktmcore::serialization::decode_message(io.schema, "g2_c_event_state", frame.body);
            if (!row) return;
            const int id = int(wire::number(*row, 1)), state = int(wire::number(*row, 2));
            if (id <= 0) return;
            if (state == 1 && events_[id] != 1) { forget_tally(); meter_ = {}; shot_.reset(); order_.clear(); }
            events_[id] = state;
            if (state != 1 && goal_ && goal_->event == id) revoke("event_closed");
            return;
        }
        if (event.forced || event.map_reply) {
            revoke("map_change");
            if (event.map_reply && io.view.server_state && io.view.server_state->character.role.number(12) != counted_.second) forget_tally();
        }
        if (io.view.server_state && io.view.server_state->character.role.number(16) <= 0) revoke("down");
        if (pending_ && !pending_->peace && frame.command == 45009 && event.combat.cast) {
            pending_->ack = wire::number(*event.combat.cast, 1); pending_->ack_at = io.now_ms;
        }
        for (const auto& h : event.combat.hits) {
            if (shot_ && h.hit.source == me && h.hit.target == shot_->actor) {
                shot_->damage += h.hit.amount;
                if (h.hit.hp <= 0) shot_.reset();   // đòn kết liễu chỉ lấy phần máu còn lại, không nói được chiêu mạnh yếu
            }
            if (h.hit.source == me && h.hit.target != me && h.hit.hp <= 0 && h.hit.target == target_) {
                std::cout << "duel=KILL target=" << target_ << " kind=" << (h.monster ? "monster" : "person") << "\n" << std::flush;
                if (h.monster) killed_[target_code_].insert(target_);
                trials_.erase(target_); dropped_.erase(target_); target_ = 0;
            }
        }
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        revoke("disconnected");
        if (pending_ && finish) (void)finish({pending_->request, contracts::RequestPhase::indeterminate, false, false}, pending_->request.session, "socket closed", false);
        pending_.reset(); events_.clear(); shot_.reset(); chasing_ = false; fought_ = false; target_ = 0; trials_.clear(); forget_tally();
    }
    [[nodiscard]] CapabilityStatus status() const override { return {pending_.has_value() || chasing_, reason_}; }
};
} // namespace
std::unique_ptr<Duelist> make_duelist(std::shared_ptr<const contracts::GameData> data, Ports ports) {
    return std::make_unique<BasicDuelist>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::combat
