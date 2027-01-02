// Hoạt động "guild_war" (KiemTheMobile#398, AGENTS.md mục "Tranh đoạt lãnh thổ") với Mover, Duelist giả. Mã map, NPC, lựa chọn chỉ là dữ liệu test.
#include "../contract/guild_war.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <map>
using namespace t;
namespace g=ktmbot::gameplay;
namespace a=ktmbot::gameplay::activities;
namespace {
constexpr int kTown=23,kFieldA=30,kFieldB=36,kOuter=86,kOuterB=87,kNpc=3406,kPillar=3424,kActor=900,kGuild=88;   // 88: lượt đầu tiên (chia hết cho kGuildWarTurns), chọn đất trống đầu tiên trong hai đất

constexpr I kSaturday=739982;   // ngày server đếm từ 1/1/0001; 30/12/2026 là 739979, thứ Tư
constexpr I kMinute=60000,kHour=60*kMinute,kDay=24*kHour;
struct Land final : c::GameData {
    Data base;std::optional<c::GuildWarDef> def;
    const std::string& source_sha()const override{return base.sha;}
    const c::MapInfo* map(int id)const override{return base.map(id);}
    std::vector<c::NpcSpot> npcs(int npc)const override{return base.npcs(npc);}
    const std::vector<c::Gate>& gates()const override{return base.gate_list;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return base.basic_attack();}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::optional<c::GuildWarDef> guild_war()const override{return def;}
};
struct FakeDuel final : g::Duelist {
    std::vector<g::DuelGoal> goals;bool open=false;int owed=0;
    bool fight(const g::DuelGoal& x)override{goals.push_back(x);open=true;return true;}
    void stop()override{open=false;}
    c::TickResult tick(c::GameIo&)override{if(owed)--owed;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {owed>0,{}};}
};
s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},{"goods_data","int",{}},{"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}},{"sprite_chat","text text text int *goods_data",{}},
        {"local_map_monster_data","text int int bool bool",{}},{"guild_war_mini_map","int text int text int int",{}},
        {"specials","*local_map_monster_data",{}},{"owners","*guild_war_mini_map",{}}});
    if(!out)throw std::runtime_error("schema");return *out;
}
std::shared_ptr<Land> world_data(){
    auto d=std::make_shared<Land>();
    for(int id:{kTown,kFieldA,kFieldB,kOuter,kOuterB,1,7})d->base.add_map(id);
    int x=100;
    for(int id:{kFieldA,kFieldB,kOuter,kOuterB}){
        d->base.gate_list.push_back({kTown,id,{x+=20,500},50,id,{50,50}});d->base.gate_list.push_back({id,kTown,{50,50},50,kTown,{300,300}});
    }
    d->base.npc_spots={{kTown,kNpc,{200,200}}};
    const std::vector<c::Point> pillars{{100,100},{400,100},{600,600}};
    c::GuildWarDef def;
    def.lands={{1,kFieldA,"Vân Trung Trấn",kPillar,pillars},{7,kFieldB,"Long Tuyền Thôn",kPillar,pillars},{kOuter,kOuter,"Thái Hành Cổ Kính",kPillar,pillars},{kOuterB,kOuterB,"Đại Tán Quan",kPillar,pillars}};
    def.near={{kOuter,{kOuterB}}};def.days={6,7};def.open={20,0};
    def.register_ms=5*kMinute;def.war_ms=50*kMinute;def.last_ms=5*kMinute;def.award_ms=5*kMinute;
    def.clerks={{kTown,kNpc,{200,200}}};def.selections={4,3};
    d->def=def;return d;
}
struct Rig {
    int clicks_=0;MockMover mover;FakeDuel duel;World w;std::shared_ptr<Land> d=world_data();std::unique_ptr<g::Activity> x;
    explicit Rig(bool master=true,bool on=true,I guild=kGuild){
        w.schema=schema();w.receiver.context.active=true;
        w.bind(kTown,200,200,{},90,3);set(25,100);set(6,guild);set(38,master?1:0);
        w.receiver.world.population.residents[kActor]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(kActor)}},{2,{I(kNpc)}},{5,{I(200)}},{6,{I(200)}}});
        make(on);clock(0);
    }
    template<class F> auto io(F&& f){return w.with(std::forward<F>(f));}
    void make(bool on){x=a::make_guild_war(d,{mover,duel});config(on);x->set_active(true);}
    void config(bool on){x->set_behavior_config(fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000,"revive_per_hour":4,"activity_guild_war":)")+(on?"true":"false")+"}"));}
    void set(int tag,I value){w.receiver.world.character.role.set(tag,value);}
    // Phút tính từ lúc mở tuyên chiến theo lịch (thứ Bảy 20:00).
    void clock(I minute,I day=kSaturday){
        s::Bytes body{0x18};
        for(auto v=std::uint64_t(day*kDay+20*kHour+minute*kMinute);;v>>=7){if(v<128){body.push_back(std::uint8_t(v));break;}body.push_back(std::uint8_t(v|128));}
        io([&](c::GameIo& i){x->observe({23,body},{},i);return 0;});
    }
    std::map<I,int> declared_by;   // chữ "Đã tuyên chiến:N" server ghi trên từng đất
    void dialog(std::vector<I> choices,const std::string& words="Quan Lãnh Thổ"){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{ch>0&&ch<1000?"Đất | Đã tuyên chiến:"+std::to_string(declared_by[ch]):std::string("lựa chọn")}});
        w.message(*x,50005,"g2_c_lua_npcdialog",{{1,{I(50+I(w.sent.size()))}},{2,{I(kActor)}},{3,{words}},{4,{options}}});
    }
    void chat(int channel,const std::string& words,const std::string& from=""){
        w.message(*x,159,"sprite_chat",{{1,{from}},{2,{std::string()}},{3,{words}},{4,{I(channel)}}});
    }
    void declared(const std::string& land,const std::string& from=""){chat(2,"Bang hội đã Tuyên Chiến Thành công với lãnh thổ ["+land+"] !",from);}
    void owners(std::vector<std::tuple<I,std::string,I,I>> rows){
        s::List out;for(auto& [guild,name,map,type]:rows)out.push_back({s::Object{{1,{guild}},{2,{name}},{3,{map}},{5,{type}}}});
        w.message(*x,50123,"owners",{{1,{out}}});
    }
    void pillars(std::vector<std::string> names){
        s::List out;const auto& at=d->def->lands[0].pillars;
        for(std::size_t i=0;i<names.size();++i)out.push_back({s::Object{{1,{names[i]}},{2,{I(at[i].x)}},{3,{I(at[i].y)}},{4,{false}},{5,{true}}}});
        w.message(*x,50150,"specials",{{1,{out}}});
    }
    void text_hp(){io([&](c::GameIo& i){x->observe({161,{}},{},i);return 0;});}   // một gói bất kỳ để hoạt động thấy máu mới
    void place(int map,int px,int py){set(12,map);set(13,px);set(14,py);}
    c::TickResult tick(int n=1,std::uint64_t step=600){auto r=c::TickResult::idle;for(int i=0;i<n;++i)r=w.tick(*x,step);return r;}
    int count(int command)const{return int(std::count(w.sent.begin(),w.sent.end(),command));}
    bool ready(){return io([&](auto& i){return x->ready(i);});}
    bool unfinished(){return io([&](auto& i){return x->unfinished(i);});}
    bool resting(){return io([&](auto& i){return !x->ready(i)&&!x->meeting(i)&&!x->unfinished(i);})&&!x->status().busy;}
    std::string reason()const{return x->status().reason;}
    int going()const{return mover.goals.empty()?0:mover.goals.back().map;}
    I last_choice(){
        for(auto f=w.frames.rbegin();f!=w.frames.rend();++f)if(f->command==50006){
            auto row=s::decode_message(w.schema,"c2_g_lua_npcdialog",f->body);check(bool(row),"giải mã 50006");
            for(auto& [tag,value]:*row)if(tag==3)if(auto n=std::get_if<I>(&value.data))return *n;
        }
        return 0;
    }
    // Bang chủ đứng ở Quan Lãnh Thổ, tuyên chiến tới câu trả lời cuối; trả về đất đã chọn.
    I declare(std::vector<std::tuple<I,std::string,I,I>> held={}){
        (void)tick(2);owners(std::move(held));(void)tick(3);
        for(int i=0;i<100&&count(50004)==clicks_;++i)(void)tick();   // chờ tới lượt
        clicks_=count(50004);(void)tick(2);dialog({-4,-1,-7});(void)tick(3);
        check(last_choice()==-4,"bấm Tuyên chiến");
        dialog({7,1});(void)tick(3);const auto land=last_choice();
        dialog({land,1000},"Bạn có chắc?");(void)tick(3);check(last_choice()==land,"xác nhận");
        dialog({},"Tuyên chiến thành công với lãnh thổ");(void)tick(2);
        return land;
    }
    void fight(int map=kFieldA){place(map,100,100);clock(6);set(10,5);(void)tick(2);}
};
void off(){
    Rig r(true,false);
    for(int m:{-5,0,3,10,52,57}){r.clock(m);r.declared("Vân Trung Trấn");(void)r.tick(3);check(r.resting(),"tắt thì không giữ chỗ");}
    check(r.w.sent.empty()&&r.mover.goals.empty()&&r.duel.goals.empty()&&r.reason()=="đang tắt","tắt thì không gửi gì, không đi đâu");
}
void when(){
    Rig n(true,true,0);(void)n.tick(3);check(n.resting()&&n.w.sent.empty()&&n.reason()=="chưa có bang hội","chưa có bang");
    Rig e;e.clock(-20);(void)e.tick(3);check(e.resting()&&e.w.sent.empty(),"chưa tới giờ");
    e.clock(0,kSaturday-1);check(e.resting(),"thứ Sáu không có trận");
    e.clock(-9);check(e.ready(),"bang chủ tới sớm");
    Rig m(false);m.clock(-9);check(m.resting(),"thành viên không cần tới sớm");
    m.clock(1);(void)m.tick(2);m.owners({});(void)m.tick(2);
    check(m.resting()&&m.reason()=="chờ bang chủ tuyên chiến"&&m.count(50123)==1&&m.mover.goals.empty(),"bang chưa tuyên chiến: hỏi một lần rồi chờ");
    Rig old;old.d->def.reset();old.make(true);old.clock(1);(void)old.tick(3);check(old.resting()&&old.w.sent.empty(),"dữ liệu không có thì không có hoạt động");
}
void declares(){
    Rig r;check(r.declare()==1,"hai đất cùng trống: theo mã bang");
    (void)r.tick(3);check(r.going()==kFieldA,"rồi tới map đánh");
    const auto clicks=r.count(50004);r.place(kFieldA,100,100);(void)r.tick(5);
    check(r.count(50004)==clicks&&r.duel.goals.empty()&&!r.unfinished(),"tới nơi thì chờ, không tuyên chiến lại, chưa đánh");
    // Vào trận rồi thua: lần sau chọn đất khác.
    r.fight();check(r.unfinished(),"đang trong trận");
    r.clock(56);(void)r.tick();r.clock(61);(void)r.tick();
    r.set(10,0);r.place(kTown,200,200);r.clock(0,kSaturday+1);
    check(r.declare()==7,"thua thì lần sau đổi đất");
    Rig far;far.d->base.gate_list.erase(far.d->base.gate_list.begin());far.make(true);far.clock(0);check(far.declare()==7,"bỏ đất không có đường tới");
}
void refused(){
    Rig r;
    for(int i=0;i<8;++i){(void)r.tick(3);if(i==0)r.owners({});r.dialog({-1,-7},"Chưa tới lúc");(void)r.tick(20);}
    const auto clicks=r.count(50004);(void)r.tick(40);
    check(clicks<=3&&r.count(50004)==clicks&&r.resting(),"NPC từ chối mãi thì thôi");
    r.declared("Long Tuyền Thôn");(void)r.tick(3);check(r.going()==kFieldB,"về sau biết đất thì vẫn đi");
}
void member(){
    Rig r(false);r.clock(2);(void)r.tick();
    r.declared("Long Tuyền Thôn","Kẻ Lạ");(void)r.tick(2);check(r.mover.goals.empty(),"người chơi gõ thì không tin");
    r.declared("Long Tuyền Thôn");(void)r.tick(3);check(r.going()==kFieldB,"nghe kênh bang thì tới");
    const auto kept=r.x->memory();r.make(true);r.clock(8);r.mover.goals.clear();
    check(r.io([&](auto& i){return r.x->recall(kept,i);})&&!r.io([&](auto& i){return r.x->recall("9 1 .",i);}),"đọc lại trí nhớ, không nhận phiên bản lạ");
    (void)r.tick(3);check(r.going()==kFieldB,"khởi động lại giữa trận vẫn biết đất");
    Rig late(false);late.clock(10);(void)late.tick(2);late.owners({{kGuild+1,"Tuyên Chiến :Bang Khác",1,3},{kGuild,"Tuyên Chiến :Bang Ta",7,3}});(void)late.tick(3);
    check(late.going()==kFieldB,"lỡ câu ở kênh bang thì hỏi 50123");
    Rig outer(false);outer.clock(1);(void)outer.tick(2);outer.owners({{kGuild,"Bang Ta",kOuter,1}});(void)outer.tick(3);
    check(outer.going()==kOuterB,"có đất ngoài thì tới đất liền kề");
}
void by_notice(){
    Rig r(false);r.clock(-300);(void)r.tick(2);check(r.resting(),"ngoài giờ");
    r.chat(1,"Lãnh thổ chiến đang bước vào thời kỳ tuyên chiến, hãy đến Quan Lãnh Thổ","Kẻ Lạ");check(r.resting(),"người chơi gõ thì không tin");
    r.chat(1,"Lãnh thổ chiến đang bước vào thời kỳ tuyên chiến, hãy đến Quan Lãnh Thổ");
    r.declared("Vân Trung Trấn");(void)r.tick(3);check(r.going()==kFieldA,"GM mở ngoài lịch thì theo thông báo của server");
    r.place(kFieldA,100,100);r.set(10,5);(void)r.tick(2);check(!r.unfinished(),"chưa tới giờ đánh");
    r.chat(1,"Lãnh thổ chiến đã bước vào thời kỳ Chinh Chiến,các Bang Hội hãy mau di chuyển");(void)r.tick(2);check(r.unfinished()&&r.duel.open,"GM cho đánh sớm");
    r.chat(1,"Tranh đoạt lãnh thổ đã tới hồi kết thúc! Hãy tới Quan Lãnh Thổ để nhận thưởng");
    check(!r.unfinished()&&!r.duel.open,"hết trận: thôi đánh ngay, chưa cần tới nhịp sau");
    const auto given=r.duel.goals.size();(void)r.tick(4);check(r.duel.goals.size()==given&&r.going()==kTown,"đi nhận thưởng");
}
void battle(){
    Rig r(false);r.clock(2);r.declared("Vân Trung Trấn");r.fight();
    check(r.unfinished()&&r.duel.open,"đánh");
    const auto goal=[&]{return r.duel.goals.back();};
    check(goal().event==a::kGuildWarEvent&&goal().map==kFieldA&&goal().siege==kPillar&&goal().hold.x==100&&goal().until_ms<=r.w.now+g::kDuelLeaseMs,"phép ngắn hạn, phá trụ đầu tiên");
    check(r.count(50150)==1,"hỏi trụ");(void)r.tick(5);check(r.count(50150)==1,"không hỏi dồn");(void)r.tick(8);check(r.count(50150)==2,"rồi hỏi lại");
    r.owners({{kGuild,"Tuyên Chiến :Bang Ta",1,3}});
    r.pillars({"<b><color=#00ff2a>Bang Ta</color></b>","<b>Bang Địch</b>",""});(void)r.tick();check(goal().hold.x==400,"có trụ rồi thì chiếm trụ kế bên");
    r.pillars({"Bang Ta","Bang Ta","Bang Ta"});(void)r.tick();check(goal().hold.x==100,"đủ hết thì giữ trụ gần nhất");
    r.pillars({"Bang Địch","Bang Ta","Bang Ta"});(void)r.tick();check(goal().hold.x==100&&r.reason().find("chiếm")!=std::string::npos,"mất trụ thì chiếm lại");
    // Ngã rồi đi lại; ngã nhiều thì để dành lần sống lại mà đi nhận thưởng.
    for(int i=0;i<2;++i){
        r.duel.owed=2;r.set(16,0);r.text_hp();(void)r.tick(2);check(!r.duel.open&&!r.duel.owed,"ngã thì thôi đánh, đóng nốt chiêu đang chờ để Sống sót bấm hồi sinh được (KiemTheMobile#506)");
        r.mover.goals.clear();r.place(kTown,300,300);r.set(10,0);r.set(16,100);r.text_hp();(void)r.tick(3);check(r.going()==kFieldA,"sống lại thì đi lại");
        r.place(kFieldA,100,100);r.set(10,5);(void)r.tick(3);check(r.duel.open,"đánh tiếp");
    }
    r.set(16,0);r.text_hp();r.place(kTown,300,300);r.set(16,100);r.text_hp();(void)r.tick(2);
    check(r.resting(),"ngã đủ số lần thì nghỉ chờ nhận thưởng");
    r.clock(56);check(r.ready(),"hết trận vẫn đi nhận thưởng");
}
void outsider(){
    Rig r(false);r.clock(2);r.declared("Vân Trung Trấn");r.place(kFieldA,100,100);r.clock(6);
    (void)r.tick(70);check(!r.unfinished()&&r.duel.goals.empty()&&r.reason().find("không tham chiến")!=std::string::npos,"server không xếp phe thì không đánh, thôi trận này");
}
void award(){
    Rig r(false);r.clock(2);r.declared("Vân Trung Trấn");r.fight();r.clock(56);r.set(10,0);r.place(kTown,200,200);
    r.set(5,79);check(!r.ready(),"chưa đủ cấp");r.set(5,90);r.set(25,0);check(!r.ready(),"túi đầy");r.set(25,100);
    check(r.ready()&&r.x->bag_slots()==1,"nhận được");
    (void)r.tick(3);r.dialog({-3,-1});(void)r.tick(3);check(r.last_choice()==-3,"bấm Phần thưởng");
    r.dialog({1,1000},"đã đạt được kết quả sau:<br>Lãnh thổ đánh chiếm được :</color></b><br><b> Vân Trung Trấn </b>");(void)r.tick(3);check(r.last_choice()==1,"nhận");
    r.dialog({},"Nhận thưởng thành công!");(void)r.tick(3);
    const auto clicks=r.count(50004);(void)r.tick(30);check(r.resting()&&r.count(50004)==clicks&&r.x->bag_slots()==0,"nhận một lần");
    check(r.x->memory().ends_with(" 0 ."),"chiếm được thì không ghi là thua");
    Rig n(false);n.clock(56);check(n.resting(),"không vào trận thì không có thưởng");
    Rig lost(false);lost.clock(2);lost.declared("Vân Trung Trấn");lost.fight();lost.clock(56);lost.set(10,0);lost.place(kTown,200,200);
    (void)lost.tick(3);lost.dialog({-3,-1});(void)lost.tick(3);
    lost.dialog({1,1000},"Lãnh đã bảo vệ thành công :<b> Vân Trung Trấn </b>");(void)lost.tick(3);lost.dialog({},"Nhận thưởng thành công!");(void)lost.tick(3);
    check(lost.x->memory().ends_with(" 1 1 ."),"chỉ giữ được đất cũ thì đất tuyên chiến vẫn là thua");
}
void rivals(){
    // Hai bang bot, cùng dữ liệu: bang sau tới lượt thì thấy số của bang trước, mỗi bang một đất.
    Rig one;const auto first=one.declare();
    for(I guild:{kGuild+1,kGuild+2,kGuild+4}){
        Rig two(true,true,guild);two.declared_by[first]=1;
        (void)two.tick(2);two.owners({});(void)two.tick(3);check(two.count(50004)==0&&two.reason()=="chờ tới lượt bang mình tuyên chiến","chưa tới lượt thì chưa hỏi");
        check(two.declare()!=first,"hai bang chọn hai đất khác nhau");
    }
    Rig owned;check(owned.declare({{kGuild+5,"Bang Khác",1,2}})==7,"đất bang khác đang giữ cũng không còn trống");
    // Hết đất trống: gặp nhau ở cùng một đất, cùng nhắm một trụ, mỗi bên đánh theo phe của mình.
    Rig three(true,true,kGuild+2);three.declared_by={{1,1},{7,1}};
    check(three.declare()==first,"hết đất trống thì tới đất đã có bang");
    one.fight();three.fight();
    check(one.duel.open&&three.duel.open&&one.duel.goals.back().map==three.duel.goals.back().map&&one.duel.goals.back().hold.x==three.duel.goals.back().hold.x,"gặp nhau ở cùng một trụ");
    one.clock(56);three.clock(56);(void)one.tick(2);(void)three.tick(2);check(!one.duel.open&&!three.duel.open,"hết trận thì thôi");
}
void switched_off(){
    Rig r(false);r.clock(2);r.declared("Vân Trung Trấn");r.fight();check(r.duel.open,"đang đánh");
    r.config(false);const auto given=r.duel.goals.size();(void)r.tick(4);check(!r.duel.open&&r.duel.goals.size()==given&&r.resting(),"tắt giữa trận");
    Rig m(false);m.clock(2);m.declared("Vân Trung Trấn");m.fight();m.x->interrupted({});check(!m.duel.open,"mất kết nối: thôi đánh");
}
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"off",&off},{"when",&when},{"declares",&declares},{"refused",&refused},{"member",&member},{"by-notice",&by_notice},{"battle",&battle},
        {"outsider",&outsider},{"award",&award},{"rivals",&rivals},{"switched-off",&switched_off}})
        try{run();std::cerr<<"guild-war "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"guild-war "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cerr<<"guild-war checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
