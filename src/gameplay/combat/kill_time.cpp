// Tối đa bao lâu một con quái (KiemTheMobile#298, AGENTS.md mục "Tối đa bao lâu một con"): phần tính toán, không đụng tới gói hay log.
#include "kill_clock.hpp"
#include <algorithm>
#include <cmath>

namespace ktmbot::gameplay::combat {
std::optional<double> loss_rate(const std::vector<KillSample>& samples){
    if(samples.size()<kKillSamplesMin)return {};
    double lost=0,ms=0;
    for(auto i=samples.size()-std::min(samples.size(),kKillSamplesMax);i<samples.size();++i){
        lost+=double(samples[i].lost);ms+=double(samples[i].ms);
    }
    if(lost<=0||ms<=0)return {};
    return lost*1000/ms;
}
std::optional<std::uint64_t> kill_need_ms(std::int64_t hp,std::optional<double> rate){
    if(hp<=0||!rate||*rate<=0)return {};
    return std::uint64_t(std::ceil(double(hp)*1000/ *rate));
}
bool may_start(std::optional<std::uint64_t> need_ms,const KillRule& rule){return !need_ms||*need_ms<=rule.limit_ms;}

KillOutlook watch_kill(const std::vector<KillPoint>& points,const KillRule& rule){
    KillOutlook out;
    if(points.empty())return out;
    const auto& last=points.back();
    const double cap=double(rule.limit_ms)*(100+rule.slack_percent)/100;
    std::optional<std::uint64_t> bad_since;   // đầu của dãy điểm xấu liền nhau tới điểm cuối
    std::size_t from=0;
    for(std::size_t i=0;i<points.size();++i){
        const auto& p=points[i];
        while(p.fought_ms-points[from].fought_ms>3*rule.probe_ms)++from;
        const double ms=double(p.fought_ms-points[from].fought_ms);
        const double rate=ms>0?double(points[from].hp-p.hp)*1000/ms:0;
        const double total=rate>0?double(p.fought_ms)+double(p.hp)*1000/rate:0;
        if(&p==&last){out.rate=rate;out.total_ms=std::uint64_t(std::ceil(total));}
        if(p.fought_ms-points.front().fought_ms<rule.probe_ms)continue;
        if(rate<=0||total>cap){if(!bad_since)bad_since=p.fought_ms;}
        else bad_since.reset();
    }
    if(last.hp<=0)return out;
    if(double(last.fought_ms)>=cap)out.verdict=KillVerdict::limit;
    else if(bad_since&&last.fought_ms-*bad_since>=rule.probe_ms)out.verdict=out.rate<=0?KillVerdict::healing:KillVerdict::slow;
    return out;
}

void KillClock::configure(const KillRule& rule,const std::string& skill_order){
    if(order_!=skill_order){forget_all();order_=skill_order;}
    if(rule.limit_ms!=rule_.limit_ms||rule.probe_ms!=rule_.probe_ms||rule.slack_percent!=rule_.slack_percent){refused_.clear();skipped_.clear();proofs_.clear();}
    rule_=rule;
}
void KillClock::power(PowerMark now){
    if(mark_&&*mark_!=now)forget_all();
    mark_=std::move(now);
}
void KillClock::forget_all(){samples_.clear();quick_={};quick_hits_=0;refused_.clear();proofs_.clear();new_session();}
void KillClock::new_session(){dry_={};fights_.clear();skipped_.clear();current_=0;}
void KillClock::trial(int map,int monster){
    refused_.erase({map,monster});dry_={};last_rate_=0;
    std::erase_if(fights_,[&](const auto& f){return f.second.monster==monster;});
    if(!fights_.contains(current_))current_=0;
}
void KillClock::hit(std::int64_t actor,int map,int monster,std::int64_t before,std::int64_t after,std::uint64_t now,bool own){
    if(own||after<=0)dry_={};
    KillSample before_last;   // máu đã mất và thời gian tới đòn áp chót
    if(!fights_.contains(actor)){
        if(!own)return;   // chưa đánh trúng lần nào: không có gì để đo
        // Chỉ nhớ một số con gần nhất: con bỏ dở từ lâu thì quái đã hồi đầy.
        constexpr std::size_t keep=64;
        if(fights_.size()>=keep)fights_.erase(std::min_element(fights_.begin(),fights_.end(),
            [](const auto& a,const auto& b){return a.second.hit_at<b.second.hit_at;}));
        Fight f;f.map=map;f.monster=monster;f.hp=before;f.from=after;f.points={{0,after}};f.point_at=now;
        fights_[actor]=std::move(f);
    }else{
        auto& f=fights_[actor];
        before_last={f.lost+f.from-f.last,f.fought};
        if(now-f.hit_at<=rest_ms){f.fought+=now-f.hit_at;add(f,f.fought,after,now);}
        else{f.lost+=f.from-f.last;f.from=after;f.points={{f.fought,after}};f.point_at=now;}   // vừa nghỉ xong: đo lại từ đây
    }
    auto& f=fights_[actor];
    f.hit_at=now;f.last=after;f.hits+=own;current_=actor;changed_=true;
    if(after>0)return;
    if(f.fought<=rule_.limit_ms){auto& p=proofs_[f.monster];p.hp=std::max(p.hp,f.hp);p.failed=0;}
    if(f.hits>=sample_hits&&f.fought>sample_ms){
        sample({f.lost+f.from,f.fought});
    }else quick(before_last,f.hits-own);
    fights_.erase(actor);current_=0;
}
void KillClock::sample(KillSample s){
    samples_.push_back(s);
    if(samples_.size()>kKillSamplesMax)samples_.erase(samples_.begin());
}
// Bot mạnh hạ mỗi con vài đòn: từng con quá ngắn để đo, nhiều con cộng lại thì đủ. so_far tính tới đòn áp chót, vì đòn cuối thường thừa sát thương.
void KillClock::quick(KillSample so_far,int hits){
    if(!so_far.ms)return;
    quick_.lost+=so_far.lost;quick_.ms+=so_far.ms;quick_hits_+=hits;
    if(quick_hits_<sample_hits||quick_.ms<=sample_ms)return;
    sample(quick_);quick_={};quick_hits_=0;
}
void KillClock::miss(std::int64_t actor,int map,int monster,std::int64_t hp,std::uint64_t now){
    if(dry_.map!=map||dry_.monster!=monster)dry_={map,monster,0,0};
    if(dry_.at)dry_.ms+=std::min(now-dry_.at,rest_ms);
    dry_.at=now;
    if(hp<=0)return;
    if(const auto it=fights_.find(actor);it!=fights_.end()&&now-it->second.hit_at<=rest_ms)it->second.wasted+=now-it->second.hit_at;
    hit(actor,map,monster,hp,hp,now,false);
}
void KillClock::see(std::int64_t hp,std::uint64_t now){
    const auto it=fights_.find(current_);
    if(it==fights_.end()||now-it->second.hit_at>rest_ms)return;
    auto& f=it->second;
    if(hp<=0){   // người khác hạ, hoặc đạn, độc của đòn trước
        note(f,f.fought+(now-f.hit_at),0);quick({f.lost+f.from-f.last,f.fought},f.hits);
        fights_.erase(it);current_=0;return;
    }
    if(hp!=f.points.back().hp||now-f.point_at>=point_ms)add(f,f.fought+(now-f.hit_at),hp,now);
}
void KillClock::note(const Fight& f,std::uint64_t fought,std::int64_t hp){
    if(fought&&(hp<=0||fought>=rule_.probe_ms))last_rate_=std::max(0.0,double(f.lost+f.from-std::max<std::int64_t>(0,hp))*1000/double(fought));
}
void KillClock::add(Fight& f,std::uint64_t fought,std::int64_t hp,std::uint64_t now){
    if(fought==f.points.back().fought_ms)f.points.back().hp=hp;
    else f.points.push_back({fought,hp});
    // watch_kill chỉ nhìn lại 3 lần hunt_probe_ms từ mỗi điểm của hunt_probe_ms cuối: bỏ điểm cũ hơn thì kết quả vẫn vậy.
    const auto old=std::find_if(f.points.begin(),f.points.end(),[&](const auto& p){return fought-p.fought_ms<=6*rule_.probe_ms;});
    f.points.erase(f.points.begin(),old);
    f.point_at=now;changed_=true;note(f,fought,hp);
}
KillOutlook KillClock::outlook(){
    const auto it=fights_.find(current_);
    if(!changed_||it==fights_.end())return {};
    changed_=false;
    return watch_kill(it->second.points,rule_);
}
const TooStrong* KillClock::refused(int map,int monster)const{
    const auto it=refused_.find({map,monster});
    return it==refused_.end()?nullptr:&it->second;
}
TooStrong KillClock::refuse(int map,TooStrong why){
    why.limit_ms=rule_.limit_ms;
    dry_={};current_=0;proofs_.erase(why.monster);refused_[{map,why.monster}]=why;
    return why;
}
} // namespace ktmbot::gameplay::combat
