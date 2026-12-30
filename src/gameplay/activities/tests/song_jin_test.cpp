// Hoạt động "song_jin" (KiemTheMobile#390, AGENTS.md mục "Tống Kim") với Mover, Duelist giả: báo danh, ra cổng, giao phép đánh, thôi đánh, ngã, nhận thưởng,
// rời trận, công tắc tắt. Mã map, NPC, lựa chọn chỉ là dữ liệu test.
#include "../contract/song_jin.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
namespace a=ktmbot::gameplay::activities;
namespace {
constexpr int kTown=23,kField=1635,kSongNpc=2607,kJinNpc=2608,kClerk=2504,kActor=900,kDoor=1;
constexpr I kWednesday=739979;   // 30/12/2026: ngày server báo thật, đếm từ 1/1/0001
constexpr I kMinute=60000,kHour=60*kMinute,kDay=24*kHour;
struct Land final : c::GameData {
    Data base;std::vector<c::SongJinDef> defs;
    const std::string& source_sha()const override{return base.sha;}
    const c::MapInfo* map(int id)const override{return base.map(id);}
    std::vector<c::NpcSpot> npcs(int npc)const override{return base.npcs(npc);}
    const std::vector<c::Gate>& gates()const override{return base.gate_list;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return base.basic_attack();}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::vector<c::SongJinDef> song_jin()const override{return defs;}
};
struct FakeDuel final : g::Duelist {
    std::vector<g::DuelGoal> goals;unsigned stops=0,ticks=0;bool open=false;
    bool fight(const g::DuelGoal& x)override{goals.push_back(x);open=true;return true;}
    void stop()override{++stops;open=false;}
    c::TickResult tick(c::GameIo&)override{++ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},{"c2_g_client_revive","int",{}},{"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}},{"scmap_change","int int int int int int int uint",{}},
        {"g2_c_event_notification","text text *text",{}},{"g2_c_show_message_box","int int text text *text",{}}});
    if(!out)throw std::runtime_error("schema");return *out;
}
struct Rig {
    MockMover mover;FakeDuel duel;World w;std::shared_ptr<Land> d=std::make_shared<Land>();std::unique_ptr<g::Activity> x;
    explicit Rig(bool on=true,bool doors=true){
        w.schema=schema();w.receiver.context.active=true;
        d->base.add_map(kTown);auto& f=d->base.add_map(kField);f.type="battle";
        d->base.npc_spots={{kTown,kSongNpc,{200,200}},{kTown,kJinNpc,{260,200}}};
        c::SongJinDef def;
        def.tier=1;def.map=kField;def.min_level=1;def.max_level=90;def.days={1,2,3,4,5,6,7};def.opens={{11,0},{17,0}};
        def.register_ms=600000;def.fight_ms=2700000;def.award_ms=900000;def.award_points=1000;
        if(doors)def.doors={{kSongNpc,kTown,10,kDoor},{kJinNpc,kTown,20,kDoor}};
        def.clerks={{10,{{100,100}}},{20,{{600,600}}}};
        def.gates={{10,{1,{150,100},50}},{20,{3,{550,600},50}}};
        def.foes={{2509,{400,400},20,false,0},{2512,{300,300},10,true,600000}};
        d->defs={def};
        w.bind(kTown,200,200,{},57,3);set(25,100);
        make(on);heart(10,55);
    }
    template<class F> auto io(F&& f){return w.with(std::forward<F>(f));}
    void make(bool on){x=a::make_song_jin(d,{mover,duel});config(on);x->set_active(true);}
    void config(bool on){x->set_behavior_config(fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000,"activity_song_jin":)")+(on?"true":"false")+"}"));}
    void set(int tag,I value){w.receiver.world.character.role.set(tag,value);}
    void feed(int command,s::Bytes body){
        s::Frame f{command,std::move(body)};auto ev=w.receiver.world.receive(f,w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){x->observe(f,ev,io);return 0;});
    }
    void text(int command,const std::string& body){feed(command,s::Bytes(body.begin(),body.end()));}
    void heart(I hour,I minute,I day=kWednesday){
        s::Bytes body{0x18};
        for(auto v=std::uint64_t(day*kDay+hour*kHour+minute*kMinute);;v>>=7){if(v<128){body.push_back(std::uint8_t(v));break;}body.push_back(std::uint8_t(v|128));}
        w.with([&](c::GameIo& io){x->observe({23,body},{},io);return 0;});
    }
    void npc(I actor,int code,int px,int py){
        auto& all=w.receiver.world.population.residents;all.clear();
        all[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{actor}},{2,{I(code)}},{5,{I(px)}},{6,{I(py)}}});
    }
    void dialog(std::vector<I> choices,const std::string& words="Chiến trường"){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{std::string("lựa chọn")}});
        w.message(*x,50005,"g2_c_lua_npcdialog",{{1,{I(50+I(w.sent.size()))}},{2,{I(kActor)}},{3,{words}},{4,{options}}});
    }
    void board(const std::string& name,const std::string& detail,int score=-1){
        s::List lines;if(score>=0)lines.push_back({std::string("Tích Lũy : ")+std::to_string(score)});
        w.message(*x,50061,"g2_c_event_notification",{{1,{name}},{2,{detail}},{3,{lines}}});
    }
    void fighting(int seconds,int score=0){board("Tống Kim Công Báo","TIME|"+std::to_string(seconds),score);}
    void land(int map,int px,int py){
        text(162,"17:"+std::to_string(map)+":"+std::to_string(px)+":"+std::to_string(py)+":0:0");
        const auto before=count(123);(void)tick();check(count(123)==before+1,"trả lời 162 ngay trong nhịp");
        w.message(*x,123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(map)}},{4,{I(px)}},{5,{I(py)}},{6,{I(0)}},{7,{I(-1)}},{8,{I(0)}}});
    }
    void enter(int px=100,int py=100,int camp=10){text(151,"17:5:"+std::to_string(camp));land(kField,px,py);check(at()==kField&&io([&](auto& i){return x->unfinished(i);}),"đã vào trận");}
    int at(){return int(w.receiver.world.character.role.number(12));}
    c::TickResult tick(int n=1,std::uint64_t step=600){auto r=c::TickResult::idle;for(int i=0;i<n;++i)r=w.tick(*x,step);return r;}
    int count(int command)const{return int(std::count(w.sent.begin(),w.sent.end(),command));}
    bool ready(){return io([&](auto& i){return x->ready(i);});}
    bool idle_everywhere(){return io([&](auto& i){return !x->ready(i)&&!x->meeting(i)&&!x->unfinished(i);})&&!x->status().busy;}
    std::string reason()const{return x->status().reason;}
    I last_choice(){
        auto row=s::decode_message(w.schema,"c2_g_lua_npcdialog",w.frames.back().body);check(bool(row),"giải mã 50006");
        for(auto& [tag,value]:*row)if(tag==3)if(auto n=std::get_if<I>(&value.data))return *n;
        return 0;
    }
};
void off(){
    Rig r(false);
    for(int minute=50;minute<60;++minute){r.heart(10,minute);(void)r.tick(3);check(r.idle_everywhere(),"tắt thì không báo có hẹn, không giữ chỗ suốt giờ báo danh");}
    check(r.w.sent.empty()&&r.mover.goals.empty()&&r.duel.goals.empty(),"tắt thì không gửi gói nào, không đi đâu");
}
void when(){
    Rig r;check(r.ready(),"tới giờ báo danh thì đi");
    r.heart(10,40);check(!r.ready(),"chưa tới giờ");
    r.heart(10,55);r.set(25,6);check(!r.ready(),"túi thiếu ô");r.set(25,100);
    r.set(4,0);check(!r.ready(),"chưa có môn phái");r.set(4,3);
    r.set(5,95);check(!r.ready(),"không có trận tính điểm cho cấp này");
    Rig w;w.d->defs[0].days={3};w.make(true);w.heart(10,55);check(w.ready(),"30/12/2026 là thứ Tư: ngày có trận thì đi");
    w.heart(10,55,kWednesday+1);check(!w.ready(),"thứ Năm không có trận");
    Rig n(true,false);check(!n.ready(),"NPC không còn cửa cho cấp này: không đi");
}
void registers(){
    Rig r;r.npc(kActor,kJinNpc,260,200);r.set(13,260);(void)r.tick(3);   // role 17 lẻ: Kim trước
    check(r.count(50004)==1,"mở hội thoại NPC Kim");
    r.dialog({-2,-6});(void)r.tick(2);check(r.count(50006)==0,"hội thoại không đưa ra lựa chọn của mình thì không bấm mò");
    r.npc(kActor,kSongNpc,200,200);r.set(13,200);(void)r.tick(4);r.dialog({-kDoor,-6});(void)r.tick(2);
    check(r.count(50006)==1&&r.last_choice()==-kDoor,"sang NPC phe kia, bấm đúng lựa chọn");
    r.enter();check(!r.x->memory().empty(),"nhớ số trận");
    const auto kept=r.x->memory();r.make(true);r.heart(10,55);
    check(r.io([&](auto& i){return r.x->recall(kept,i);}),"đọc lại trí nhớ");
}
void battle(){
    Rig r;r.enter();
    r.board("Chiến trường sẽ bắt đầu sau:","TIME|300");(void)r.tick(5);
    check(r.duel.goals.empty(),"chờ trận mở: không giao phép đánh");
    r.fighting(2700);(void)r.tick(3);
    check(!r.mover.goals.empty()&&r.mover.goals.back().at.x==150&&r.duel.goals.empty(),"trận mở: ra cổng trước, chưa đánh");
    r.set(13,150);(void)r.tick(3);check(r.count(123)==2,"đứng ở cổng thì xin qua");
    // Tới nơi mà không thấy ai thì hoạt động bỏ chỗ đó một lúc, nên phải có người đứng ở hai chỗ.
    auto& seen=r.w.receiver.world.population.monsters;
    seen[1]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(1)}},{6,{I(400)}},{7,{I(400)}},{9,{I(100)}},{11,{I(2509)}},{12,{I(20)}}});
    seen[2]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(2)}},{6,{I(300)}},{7,{I(300)}},{9,{I(100)}},{11,{I(2512)}},{12,{I(10)}}});
    r.text(161,"17:350:350:0");(void)r.tick();
    check(!r.duel.goals.empty()&&r.duel.goals.back().event==a::kSongJinEvent&&r.duel.goals.back().map==kField&&r.duel.goals.back().hold.x==400&&r.duel.goals.back().leash==0,"ra ngoài thì đánh, tới chỗ quái phe kia");
    check(r.duel.goals.back().until_ms<=r.w.now+g::kDuelLeaseMs,"phép ngắn hạn");
    r.fighting(2000,300);(void)r.tick();
    check(r.duel.goals.back().hold.x==300&&r.duel.goals.back().leash==a::kSongJinGuardRange,"tướng phe mình đã ra, thiếu điểm: đi giữ tướng");
    r.fighting(1500,1000);(void)r.tick();check(r.duel.goals.back().hold.x==400,"đủ điểm: đi đánh");
    // Ngã rồi sống lại trong khu của phe.
    auto given=r.duel.goals.size();r.set(16,0);(void)r.tick(2);
    check(!r.duel.open&&r.count(50011)==1,"ngã: thôi đánh, bấm về một lần");
    r.set(16,100);r.set(13,100);r.set(14,100);r.fighting(1400,1000);(void)r.tick(2);
    check(r.duel.goals.size()==given&&r.mover.goals.back().at.x==150,"sống lại trong khu: ra cổng lại, chưa giao phép");
    r.set(13,350);r.set(14,350);r.fighting(1390,1000);(void)r.tick(8);check(r.duel.open,"đánh tiếp");
    // Hết trận.
    r.board("Tống Kim Công Báo","Chiến trường đã kết thúc!",1005);
    check(!r.duel.open,"hết trận: thôi đánh ngay khi nghe bảng, chưa cần tới nhịp sau");
    given=r.duel.goals.size();
    for(int i=0;i<4;++i){r.board("Thời gian nhận thưởng còn :","TIME|900",-1);(void)r.tick(6);}
    check(r.duel.goals.size()==given,"không giao phép nữa");
    r.set(13,100);r.set(14,100);r.npc(kActor,kClerk,100,100);r.board("Thời gian nhận thưởng còn :","TIME|800");(void)r.tick(3);
    r.dialog({-1,-2});(void)r.tick(2);check(r.last_choice()==-1,"nhận thưởng trước");
    r.board("Thời gian nhận thưởng còn :","TIME|790");(void)r.tick(4);r.dialog({-2});(void)r.tick(2);check(r.last_choice()==-2,"rồi xin rời trận");
    r.w.message(*r.x,50060,"g2_c_show_message_box",{{1,{I(77)}},{2,{I(0)}},{3,{std::string("Chú ý")}},{4,{std::string("Rời?")}}});(void)r.tick();
    const auto& answer=r.w.frames.back();check(answer.command==50060&&std::string(answer.body.begin(),answer.body.end()).starts_with("77:0:OK"),"đồng ý hộp hỏi lại");
    r.land(kTown,200,200);
    check(r.idle_everywhere(),"về rồi thì xong, trận này không vào lại, đủ số trận hôm nay");
}
void switched_off(){
    Rig r;r.enter(350,350);r.fighting(2000);(void)r.tick(2);check(r.duel.open,"đang đánh");
    r.config(false);const auto given=r.duel.goals.size();
    for(int i=0;i<10;++i){r.fighting(1900-i);(void)r.tick(2);}
    check(!r.duel.open&&r.duel.goals.size()==given,"tắt giữa trận: không giao phép nữa");
    check(!r.mover.goals.empty()&&r.mover.goals.back().at.x==100,"đi tới NPC để rời trận");
}
void silence(){
    Rig r;r.enter(350,350);r.fighting(2000);(void)r.tick(2);check(r.duel.open,"đang đánh");
    (void)r.tick(40);check(!r.duel.open,"bảng thông tin im quá lâu: không chắc thì không đánh");
    r.board("Vòng PK Hỗn Chiến","TIME|60");(void)r.tick();check(!r.duel.open,"bảng lạ: không đánh");
    Rig m;m.enter(350,350);m.fighting(2000);(void)m.tick(2);m.x->interrupted({});
    check(!m.duel.open,"mất kết nối: thôi đánh");
}
}
// Trận thật 30/12: tâm cổng phe Kim ở map 1641 nằm trên ô bị chặn, bot đứng trong trại hết trận.
void blocked_spots(){
    Rig r;auto& field=r.d->base.maps[kField];
    const auto shut=[&](int px,int py){field.walkable[std::size_t(px/20)*32+std::size_t(py/20)]=0;};
    const auto open=[&](c::Point p){return field.walkable[std::size_t(p.x/20)*32+std::size_t(p.y/20)]==1;};
    shut(550,600);shut(400,400);
    r.enter(600,600,20);r.d->defs[0].foes={{2509,{400,400},10,false,0}};r.fighting(2600);(void)r.tick(2);
    check(!r.mover.goals.empty()&&open(r.mover.goals.back().at)&&std::hypot(r.mover.goals.back().at.x-550,r.mover.goals.back().at.y-600)<30,
        "tâm cổng bị chặn thì tới ô đi được trong tầm cổng");
    Rig q;q.d->base.maps[kField].walkable=field.walkable;q.enter(150,350,10);q.fighting(2000,1000);(void)q.tick(2);
    check(!q.duel.goals.empty()&&open(q.duel.goals.back().hold)&&std::hypot(q.duel.goals.back().hold.x-400,q.duel.goals.back().hold.y-400)<30,
        "chỗ quái bị chặn thì đứng ở ô đi được bên cạnh");
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"off",&off},{"when",&when},{"registers",&registers},{"battle",&battle},{"switched-off",&switched_off},{"silence",&silence},{"blocked-spots",&blocked_spots}})
        try{run();std::cerr<<"song-jin "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"song-jin "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cerr<<"song-jin checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
