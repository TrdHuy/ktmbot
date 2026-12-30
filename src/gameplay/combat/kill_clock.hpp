#pragma once
// Đồng hồ hạ quái của Hunter (KiemTheMobile#298): nhớ các con vừa hạ để đo tốc độ, thời gian đã đánh từng con, và mục tiêu đã từ chối.
// Mọi thứ chỉ đúng với một tình trạng sức mạnh (PowerMark): đổi thì quên hết.
#include "contract/combat.hpp"
#include <string>
#include <tuple>

namespace ktmbot::gameplay::combat {
class KillClock {
public:
    // Độ chính xác của thước đo (AGENTS.md mục "Tối đa bao lâu một con"), không phải hành vi.
    static constexpr std::uint64_t rest_ms=10000,sample_ms=3000,point_ms=1000;
    static constexpr int sample_hits=5;
    struct Fight {
        int map=0,monster=0,hits=0;
        std::int64_t hp=0;                            // máu lúc bắt đầu đánh
        std::int64_t from=0,last=0,lost=0;            // máu đầu đoạn này, ở đòn trúng gần nhất; máu mất ở các đoạn trước
        std::uint64_t wasted=0;                       // phần của fought dành cho đòn trượt (#276)
        std::uint64_t fought=0,hit_at=0,point_at=0;   // đã đánh tới đòn trúng gần nhất; lúc của đòn đó; lúc ghi điểm cuối
        std::vector<KillPoint> points;                // từ đòn đầu hoặc từ sau khoảng nghỉ gần nhất
    };
    void configure(const KillRule& rule,const std::string& skill_order);
    void power(PowerMark now);
    void new_session();                               // mã quái chỉ đúng trong một phiên
    [[nodiscard]] const KillRule& rule()const{return rule_;}
    [[nodiscard]] const std::optional<PowerMark>& mark()const{return mark_;}
    [[nodiscard]] std::optional<double> rate()const{return loss_rate(samples_);}
    // Tốc độ mất máu trên cả trận gần nhất đủ probe_ms, hoặc đã kết thúc bằng quái chết, do ai hạ cũng được (#318); 0 khi chưa có.
    [[nodiscard]] double last_rate()const{return last_rate_;}
    // Kết quả một đòn. own = false: con quái chết vì độc hoặc đạn của đòn trước (#271).
    void hit(std::int64_t actor,int map,int monster,std::int64_t before,std::int64_t after,std::uint64_t now,bool own=true);
    // Đòn không vào mục tiêu còn sống (KiemTheMobile#276): thời gian đó vẫn là đang đánh nó, hp là máu nó lúc này.
    void miss(std::int64_t actor,int map,int monster,std::int64_t hp,std::uint64_t now);
    // Đã ra đòn bao lâu mà không đòn nào trúng con nào của mục tiêu monster, dù đổi mục tiêu qua lại. Mỗi khoảng giữa hai đòn tính tối đa rest_ms.
    [[nodiscard]] std::uint64_t dry_ms(int monster)const{return dry_.monster==monster?dry_.ms:0;}
    void see(std::int64_t hp,std::uint64_t now);      // máu server báo của con đang đánh
    void pause(){current_=0;}                         // thôi đánh con này; đánh lại thì cộng dồn tiếp
    [[nodiscard]] std::int64_t current()const{return current_;}
    [[nodiscard]] const Fight* fight(std::int64_t actor)const{const auto it=fights_.find(actor);return it==fights_.end()?nullptr:&it->second;}
    [[nodiscard]] KillOutlook outlook();              // con đang đánh, khi có số đo mới
    static constexpr std::uint64_t forever=UINT64_MAX;
    // Có hạn thì hết hạn đo lại từ đầu: lúc đó quái đã hồi đầy, hoặc là con mới (server dùng lại mã khi quái hồi sinh).
    void skip(std::int64_t actor,std::uint64_t until=forever){skipped_[actor]=until;current_=0;if(until!=forever)fights_.erase(actor);}
    [[nodiscard]] bool skipped(std::int64_t actor,std::uint64_t now)const{const auto it=skipped_.find(actor);return it!=skipped_.end()&&now<it->second;}
    // Với sức hiện tại đã hạ được trong mốc một con cùng loại, nhiều máu không kém: một con đánh lâu là xui, chưa phải quái quá sức.
    [[nodiscard]] bool proven(const Fight& f)const{const auto it=proofs_.find(f.monster);return it!=proofs_.end()&&it->second.hp>=f.hp;}
    // Một con của loại đã hạ được vừa hết mốc. true: đủ số con liền nhau, từ chối cả loại.
    [[nodiscard]] bool overrun(int monster){return ++proofs_[monster].failed>=kKillSamplesMin;}
    void trial(int map,int monster);                  // đánh thử: quên lần từ chối và thời gian đã đánh
    [[nodiscard]] const TooStrong* refused(int map,int monster)const;
    TooStrong refuse(int map,TooStrong why);          // map: HuntGoal::map; điền limit_ms; count, usual do người gọi điền
private:
    void forget_all();
    void sample(KillSample s);
    void quick(KillSample so_far,int hits);
    void note(const Fight& f,std::uint64_t fought,std::int64_t hp);
    void add(Fight& f,std::uint64_t fought,std::int64_t hp,std::uint64_t now);
    KillRule rule_;std::string order_;std::optional<PowerMark> mark_;
    std::vector<KillSample> samples_;
    KillSample quick_;int quick_hits_=0;              // các con hạ quá nhanh, cộng dồn tới khi đủ dài để thành một mẫu (KiemTheMobile#392)
    std::map<std::int64_t,Fight> fights_;std::map<std::int64_t,std::uint64_t> skipped_;   // bỏ qua con này tới lúc nào
    struct Proof {std::int64_t hp=0;std::size_t failed=0;};   // máu nhiều nhất đã hạ trong mốc; số con liền nhau hết mốc từ lần hạ gần nhất
    std::map<int,Proof> proofs_;
    std::map<std::pair<int,int>,TooStrong> refused_;
    struct Dry {int map=0,monster=0;std::uint64_t ms=0,at=0;} dry_;
    std::int64_t current_=0;bool changed_=false;double last_rate_=0;
};
} // namespace ktmbot::gameplay::combat
