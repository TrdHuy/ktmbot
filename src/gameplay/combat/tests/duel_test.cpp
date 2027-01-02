// Duelist (KiemTheMobile#390, AGENTS.md mục "Đánh người") với World thật của core và Mover giả. Phần quan trọng nhất: mọi cách ra khỏi trận thì không còn
// gói ra chiêu nào, dù người phe kia vẫn đứng cạnh.
#include "../contract/duel.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <functional>
using namespace t;
namespace g=ktmbot::gameplay;
namespace k=ktmbot::gameplay::combat;
namespace {
constexpr int kField=1635,kWild=60,kCast=45009;
struct Arena {
    std::vector<int> prefer;MockMover mover;World w;std::shared_ptr<Data> d=std::make_shared<Data>();std::unique_ptr<g::Duelist> duel;bool lease=true;int leash=0,siege=0;c::Point hold{};
    Arena(){
        const auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},{"g2_c_use_skill","int int int int int",{}},{"g2_c_event_state","int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        d->add_map(kField).type="battle";d->add_map(kWild).type="fight";
        d->attack=c::AttackSkill{1,140,0};
        duel=k::make_duelist(d,{mover});
        duel->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
        w.bind(kField,300,300,{},60);
        side(17,5,10);state(1);
    }
    ktmcore::state::Entity& me(){return w.receiver.world.character.role;}
    void text(int command,const std::string& body){
        s::Frame f{command,s::Bytes(body.begin(),body.end())};
        auto ev=w.receiver.world.receive(f,w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){duel->observe(f,ev,io);return 0;});
    }
    void side(I role,int mode,int camp){text(151,std::to_string(role)+":"+std::to_string(mode)+":"+std::to_string(camp));}   // gói 151 thật
    void state(I on){w.message(*duel,50063,"g2_c_event_state",{{1,{I(20)}},{2,{on}}});}
    void person(I id,int x,int mode,int camp,I hp=100){
        w.receiver.world.character.peers[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{13,{I(x)}},{14,{I(300)}},{16,{hp}}});
        side(id,mode,camp);
    }
    void monster(I id,int x,int camp,int code=2509){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{id}},{6,{I(x)}},{7,{I(300)}},{9,{I(100)}},{11,{I(code)}},{12,{I(camp)}}});
    }
    void hp(I id,I left){w.receiver.world.population.monsters.at(id)->set(9,left);}
    // Đánh seconds giây, mỗi giây con id mất loss máu. Trả lại các mục tiêu đã đánh trong lúc đó.
    std::vector<I> wear(I id,I from,I loss,int seconds){
        const auto before=targets().size();
        for(int i=0;i<seconds;++i){hp(id,from-loss*i);run(1);}
        const auto all=targets();return {all.begin()+std::ptrdiff_t(before),all.end()};
    }
    bool settle(){return w.with([&](c::GameIo& io){return duel->settle(io);});}
    // Một nhịp như bộ não: settle, giao lại phép nếu hoạt động còn muốn, rồi tick. Trả lời đòn vừa gửi.
    void step(std::uint64_t ms=100){
        w.now+=ms;
        if(!settle()&&lease)(void)duel->fight({20,kField,w.now+g::kDuelLeaseMs,hold,leash,"test",siege,prefer});
        const auto before=w.sent.size();
        w.now-=600;(void)w.tick(*duel);
        for(auto i=before;i<w.sent.size();++i)if(w.sent[i]==kCast)w.message(*duel,kCast,"g2_c_use_skill_result",{{1,{I(19)}}});
    }
    void run(double seconds){for(int i=0;i<int(seconds*10);++i)step();}
    int count(int command)const{return int(std::count(w.sent.begin(),w.sent.end(),command));}
    std::vector<I> targets(){
        std::vector<I> out;
        for(const auto& f:w.frames)if(f.command==kCast){
            const auto row=s::decode_message(w.schema,"c2_g_use_skill",f.body);check(bool(row),"giải mã gói ra chiêu");
            for(const auto& [tag,value]:*row)if(const auto* n=std::get_if<I>(&value.data);n&&(*n>=900&&*n<1000))out.push_back(*n);
        }
        return out;
    }
};
void fights(){
    Arena a;a.person(900,360,5,20);a.run(5);
    check(a.count(kCast)>=2,"trong trận, người phe kia đứng cạnh: đánh");
    for(auto id:a.targets())check(id==900,"đúng người phe kia");
}
void picks(){
    Arena a;a.person(900,310,5,10);a.person(901,380,5,20);a.run(3);
    check(a.count(kCast)>0,"có đánh");for(auto id:a.targets())check(id==901,"người cùng phe đứng gần hơn thì bỏ qua");
    Arena b;b.person(900,320,0,20);b.person(901,330,5,-1);b.run(3);
    check(b.count(kCast)==0,"người không ở chế độ chiến trường, người không thuộc phe nào: không đánh");
    Arena m;m.monster(902,360,20);m.monster(903,310,10);m.run(3);
    check(m.count(kCast)>0,"quái phe kia thì đánh");for(auto id:m.targets())check(id==902,"không đánh quái phe mình");
    Arena l;l.hold={300,300};l.leash=50;l.person(900,400,5,20);l.run(3);
    check(l.count(kCast)==0,"ngoài tầm giữ chỗ thì không đuổi");
}
// Phá long trụ (KiemTheMobile#398): phe là mã bang, trụ có mã quái riêng.
void sieges(){
    const auto only=[](const std::vector<I>& v,I id){return !v.empty()&&std::all_of(v.begin(),v.end(),[&](I x){return x==id;});};
    Arena a;a.side(17,5,77);a.siege=3424;a.hold={330,300};a.leash=200;
    a.monster(902,310,1000,3413);a.monster(903,330,1000,3424);
    check(only(a.wear(903,1130000,1000,40),903),"bỏ qua lính, đánh trụ cho tới khi hạ dù quá 2 phút");
    a.person(901,360,5,88);auto before=a.targets().size();a.run(3);
    auto all=a.targets();check(only({all.begin()+std::ptrdiff_t(before),all.end()},901),"người bang khác tới thì đánh người trước, kể cả đang phá dở trụ");
    a.person(901,360,5,88,0);before=a.targets().size();a.run(3);
    all=a.targets();check(only({all.begin()+std::ptrdiff_t(before),all.end()},903),"hết người thì phá tiếp trụ");
    a.monster(903,330,77,3424);a.run(1);before=a.targets().size();a.run(4);
    check(a.targets().size()==before,"trụ đã về bang mình thì thôi");
    Arena b;b.side(17,5,77);b.siege=3424;b.hold={600,300};b.leash=100;b.person(901,340,5,88);b.run(2);
    check(only(b.targets(),901),"đang trên đường tới trụ mà có người bang khác sát bên thì đánh");
    Arena c;c.side(17,5,77);c.siege=3424;c.person(901,340,5,77);c.run(2);check(c.targets().empty(),"người cùng bang thì không");
}
// Bỏ quái hạ quá 2 phút (KiemTheMobile#436): fixture dùng hunt_probe_ms 10 giây, hunt_max_kill_ms 120 giây như mặc định.
void too_long(){
    const auto only=[](const std::vector<I>& v,I id){return !v.empty()&&std::all_of(v.begin(),v.end(),[&](I x){return x==id;});};
    Arena a;a.monster(902,330,20);a.monster(903,400,20);
    check(only(a.wear(902,1000000,1000,9),902),"chưa đo đủ thì chưa bỏ");
    (void)a.wear(902,991000,1000,3);
    check(only(a.wear(902,988000,1000,8),903),"mất 1.000 máu mỗi giây trên một triệu: bỏ, sang con khác");
    a.w.receiver.world.population.monsters.erase(903);
    check(only(a.wear(902,900000,1000,5),902),"quanh đó không còn ai khác: đánh lại, không đứng không");
    a.monster(904,410,20);
    check(only(a.wear(902,890000,1000,5),904),"có người khác tới thì bỏ con quá sức ngay");
    Arena b;b.monster(902,330,20);b.monster(903,400,20);
    check(only(b.wear(902,100000,1000,99),902),"hạ được trong 2 phút thì đánh cho xong");
    Arena n;n.monster(902,330,20);n.monster(903,400,20);
    check(only(n.wear(902,130000,1000,9),902),"chưa đo đủ");
    Arena e;e.monster(902,330,20);e.monster(903,400,20);
    check(only(e.wear(902,100000,1000,90),902),"kịp trong 2 phút: chưa bỏ");
    check(only(e.wear(902,10000,150,35),902),"sắp hạ được mà quá mốc một chút: đánh cho xong");
    Arena p;p.person(900,330,5,20,5000);p.monster(903,400,20);p.run(30);
    check(only(p.targets(),900),"người thì không áp dụng");
    Arena h;h.hold={800,300};h.monster(902,330,20);
    (void)h.wear(902,1000000,1000,14);const auto held=h.targets().size();h.run(3);
    check(h.targets().size()==held&&!h.mover.goals.empty()&&h.mover.goals.back().at.x==800,"còn chỗ khác để tới: đi tới đó, không quay lại đánh con quá sức");
}
// Quái nên đánh trước, và sổ đếm trong trận (KiemTheMobile#466).
void prefers(){
    const auto only=[](const std::vector<I>& v,I id){return !v.empty()&&std::all_of(v.begin(),v.end(),[&](I x){return x==id;});};
    Arena a;a.prefer={2600};a.monster(902,320,20);a.monster(903,400,20,2600);a.run(3);
    check(only(a.targets(),903),"quái cần hạ đứng xa hơn vẫn đánh trước");
    a.person(900,380,5,20);a.hp(903,0);auto before=a.targets().size();a.run(3);auto all=a.targets();
    check(only({all.begin()+std::ptrdiff_t(before),all.end()},900),"người vẫn trước quái");
    Arena b;b.prefer={2600};b.monster(902,330,20);b.monster(903,400,20,2600);
    (void)b.wear(903,1000000,1000,9);(void)b.wear(903,991000,1000,3);
    check(only(b.wear(903,988000,1000,8),902),"đã bỏ vì quá sức thì đánh con khác");
    check(b.duel->tally(2600).dropped==1&&b.duel->tally(2600).killed==0&&b.duel->tally(2509).dropped==0,"đếm theo mã, mỗi con một lần");
    b.duel->stop();b.run(2);check(b.duel->tally(2600).dropped==1,"thôi đánh một lúc trong trận: không đếm lại từ đầu");
    b.state(0);b.state(1);check(b.duel->tally(2600).dropped==0,"trận mới: về 0");
    Arena c;c.monster(902,330,20);c.run(2);check(c.duel->tally(2509).killed==0,"chưa hạ con nào");
    for(int i=0;i<2;++i)c.w.message(*c.duel,45014,"skill_result",{{1,{I(17)}},{2,{I(902)}},{3,{I(4)}},{4,{I(100)}},{5,{I(0)}}});
    check(c.duel->tally(2509).killed==1&&c.duel->tally(2600).killed==0,"đếm con đã hạ, một lần");
}
// Mỗi cách ra khỏi trận. Hoạt động vẫn cố giao phép (lease), trừ ca ngừng giao, để thấy chính Duelist chặn.
void leaves(){
    const std::pair<const char*,std::function<void(Arena&)>> ways[]={
        {"server báo hết sự kiện",[](Arena& a){a.state(0);}},
        {"hoạt động ngừng giao phép (tắt công tắc, bộ não đổi việc)",[](Arena& a){a.lease=false;a.run(2.2);}},
        {"gọi stop (người lái giành quyền)",[](Arena& a){a.lease=false;a.duel->stop();}},
        {"sang map khác mà server chưa trả hòa bình",[](Arena& a){a.me().set(12,kWild);}},
        {"server trả về hòa bình",[](Arena& a){a.side(17,0,-1);}},
        {"server bỏ phe của mình",[](Arena& a){a.side(17,5,-1);}},
        {"mình ngã",[](Arena& a){a.me().set(16,0);}},
        {"mất kết nối",[](Arena& a){a.duel->interrupted({});}},
    };
    for(const auto& [name,leave]:ways){
        Arena a;a.person(900,340,5,20);a.monster(902,330,20);a.run(3);
        check(a.count(kCast)>0,std::string(name)+": trước đó có đánh");
        leave(a);
        const auto before=a.count(kCast);a.run(20);
        check(a.count(kCast)==before,std::string(name)+": không còn đòn nào");
    }
    Arena out;out.w.receiver.world.character.role.set(12,kWild);out.side(17,0,-1);out.person(900,320,5,20);out.run(10);
    check(out.count(kCast)==0,"ngoài trận có người ở chế độ chiến trường đứng cạnh: không đánh");
    Arena unknown;unknown.duel=k::make_duelist(unknown.d,{unknown.mover});
    unknown.duel->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
    unknown.person(900,320,5,20);unknown.run(10);
    check(unknown.count(kCast)==0&&unknown.count(151)==0,"chưa nghe server báo trận mở: không đánh, cũng không xin về hòa bình giữa trận");
}
void permits(){
    Arena a;(void)a.settle();
    check(!a.duel->fight({0,kField,a.w.now+100,{},0,""})&&!a.duel->fight({20,0,a.w.now+100,{},0,""}),"thiếu sự kiện hoặc map");
    check(!a.duel->fight({20,kField,a.w.now+g::kDuelLeaseMs+1,{},0,""}),"phép quá dài");
}
void peace(){
    Arena a;a.run(1);a.me().set(12,kWild);a.run(4);
    check(a.count(151)==0,"vừa ra: chờ server tự trả trước");
    a.run(40);check(a.count(151)==1,"server quên trả: đúng một gói trong một phút");
    const auto& body=std::find_if(a.w.frames.begin(),a.w.frames.end(),[](const auto& f){return f.command==151;})->body;
    check(std::string(body.begin(),body.end())=="17:0","xin về hòa bình");
    Arena q;q.run(1);q.me().set(12,kWild);
    for(int i=0;i<200&&q.count(151)==0;++i)q.step();
    q.side(17,0,-1);q.run(1);
    check(!q.settle()&&!q.w.finished.empty()&&q.w.finished.back()==c::RequestPhase::confirmed,"server báo hòa bình thì xong, bot làm việc khác");
    Arena n;n.run(1);n.me().set(12,kWild);n.run(400);
    check(n.count(151)==k::kPeaceTries&&!n.settle(),"server không trả lời: thôi sau vài lần, không giữ bot mãi");
    Arena h;h.me().set(12,kWild);h.side(17,3,-1);h.run(30);
    check(h.count(151)==0,"chế độ do người chọn thì để yên");
    Arena other;other.duel=k::make_duelist(other.d,{other.mover});
    other.duel->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
    other.me().set(12,kWild);other.run(30);
    check(other.count(151)==0,"báo danh xong, chưa vào map trận mà server đã đặt chế độ chiến trường: không xin về hòa bình");
}
// Chiêu đòi cấp cao nhất mà gần như không gây sát thương (KiemTheMobile#508): đo đủ thì chuyển sang chiêu đau hơn.
void measures(){
    constexpr int weak=822,strong=36;
    const auto casts=[&](const std::string& order,int seconds){
        Arena a;
        for(const auto& [id,level]:{std::pair{weak,90},{strong,30}}){
            auto& s=a.d->skill_list[id];s.id=id;s.range=200;s.type=5;s.max_level=20;s.require_level=level;s.damage=s.target_enemy=true;
        }
        c::FactionDef f;f.id=10;c::FactionRoute r;r.id=1;r.skills={strong,weak};f.routes={r};a.d->faction_list={f};
        a.duel->set_behavior_config(fixture::behavior(R"({"build_branch":1,"decision_ms":500,"reply_ms":3000,"hunt_skill_order":")"+order+"\"}"));
        a.me().set(4,10);a.me().set(5,119);
        s::List rows;for(int id:{1,weak,strong})rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(1)}}}});
        std::erase_if(a.me().fields,[](const auto& x){return x.first==28;});a.me().fields.emplace_back(28,s::Value{std::move(rows)});
        a.person(900,360,5,20,5000000);
        std::vector<int> used;std::size_t seen=0;
        for(int i=0;i<seconds*10;++i){
            a.step();
            for(;seen<a.w.frames.size();++seen){
                const auto& sent=a.w.frames[seen];if(sent.command!=kCast)continue;
                const auto row=s::decode_message(a.w.schema,"c2_g_use_skill",sent.body);check(bool(row),"giải mã gói ra chiêu");
                int id=0;for(const auto& [tag,value]:*row)if(const auto* n=std::get_if<I>(&value.data);n&&(*n==weak||*n==strong))id=int(*n);
                used.push_back(id);
                a.w.message(*a.duel,45014,"skill_result",{{1,{I(17)}},{2,{I(900)}},{3,{I(4)}},{4,{I(id==strong?6500:8)}},{5,{I(4000000)}}});
            }
        }
        return used;
    };
    const auto m=casts("measured",60);
    check(m.size()>30&&m.front()==weak,"chưa đo thì theo thứ tự cũ");
    check(std::count(m.begin(),m.end(),weak)<=12,"đo đủ rồi thì không dùng chiêu yếu nữa");
    check(std::all_of(m.end()-10,m.end(),[&](int id){return id==strong;}),"dùng chiêu đau nhất");
    const auto s=casts("strongest",20);
    check(!s.empty()&&std::all_of(s.begin(),s.end(),[&](int id){return id==weak;}),"chọn theo cấp cao thì giữ nguyên như cũ");
}
// Chiêu xếp sau bắn được từ xa nhưng đang hồi: lại gần cho chiêu xếp trước, không đứng chờ (KiemTheMobile#508).
void closes_in(){
    constexpr int reach=823,main=47;
    const auto walked=[&](int first){
        Arena a;
        for(const auto& [id,range]:{std::pair{reach,400},{main,100}}){
            auto& s=a.d->skill_list[id];s.id=id;s.range=range;s.type=5;s.max_level=20;s.require_level=id==first?90:30;s.damage=s.target_enemy=true;
        }
        c::FactionDef f;f.id=10;c::FactionRoute r;r.id=1;r.skills={main,reach};f.routes={r};a.d->faction_list={f};
        a.duel->set_behavior_config(fixture::behavior(R"({"build_branch":1,"decision_ms":500,"reply_ms":3000,"hunt_skill_order":"strongest"})"));
        a.me().set(4,10);a.me().set(5,119);
        s::List rows;for(int id:{1,reach,main})rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(1)}}}});
        std::erase_if(a.me().fields,[](const auto& x){return x.first==28;});a.me().fields.emplace_back(28,s::Value{std::move(rows)});
        a.person(900,550,5,20,5000000);a.run(5);
        check(a.count(kCast)>0,"trong tầm chiêu nào thì vẫn đánh chiêu đó");
        return !a.mover.goals.empty();
    };
    check(walked(main),"chiêu chính tầm ngắn: lại gần");
    check(!walked(reach),"chiêu chính tầm xa: đứng xa mà đánh");
}
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"fights",&fights},{"picks",&picks},{"sieges",&sieges},{"too-long",&too_long},{"prefers",&prefers},{"leaves",&leaves},{"permits",&permits},{"peace",&peace},{"measures",&measures},{"closes-in",&closes_in}})
        try{run();std::cerr<<"duel "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"duel "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cerr<<"duel checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
