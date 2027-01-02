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
    Data base;std::vector<c::SongJinDef> defs;std::map<int,std::vector<int>> drops;
    std::vector<int> droppers(int item)const override{auto it=drops.find(item);return it==drops.end()?std::vector<int>{}:it->second;}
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
    std::vector<g::DuelGoal> goals;unsigned stops=0,ticks=0;bool open=false;int owed=0;   // owed: còn bấy nhiêu nhịp mới đóng xong chiêu đang chờ
    bool fight(const g::DuelGoal& x)override{goals.push_back(x);open=true;return true;}
    void stop()override{++stops;open=false;}
    c::TickResult tick(c::GameIo&)override{++ticks;if(owed)--owed;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {owed>0,{}};}
    std::map<int,Tally> tallies;
    Tally tally(int monster)const override{auto it=tallies.find(monster);return it==tallies.end()?Tally{}:it->second;}
};
struct FakeLooter final : g::Looter {
    std::vector<g::GroundDrop> ground;std::vector<I> taken;unsigned stops=0;bool busy=false;
    bool has_pending_drop()const override{return busy;}
    std::vector<g::GroundDrop> ours(const c::GameIo&)const override{return ground;}
    bool take(I id)override{taken.push_back(id);return busy=true;}
    void stop_take()override{++stops;busy=false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct FakeErrand final : g::BattleErrand {
    g::BattleWant wanted;c::TickResult result=c::TickResult::working;unsigned visits=0,leaves=0;
    g::BattleWant want(const c::GameIo&)const override{return wanted;}
    c::TickResult visit(c::GameIo&)override{++visits;return result;}
    void leave(c::GameIo&)override{++leaves;}
};
s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},{"c2_g_client_revive","int",{}},{"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}},{"scmap_change","int int int int int int int uint",{}},
        {"g2_c_event_notification","text text *text",{}},{"g2_c_show_message_box","int int text text *text",{}}});
    if(!out)throw std::runtime_error("schema");return *out;
}
struct Rig {
    MockMover mover;FakeDuel duel;FakeLooter looter;FakeErrand errand;bool helped=false;std::string keys;World w;std::shared_ptr<Land> d=std::make_shared<Land>();std::unique_ptr<g::Activity> x;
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
    void make(bool on){x=a::make_song_jin(d,helped?a::SongJinPorts{mover,duel,&looter,&errand}:a::SongJinPorts{mover,duel});config(on);x->set_active(true);}
    void config(bool on){x->set_behavior_config(fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000,"activity_song_jin":)")+(on?"true":"false")+keys+"}"));}
    // Nối Thương Hội và Looter; NPC 2965 đứng ở (500,300) của map trận, quái 11 (phe Kim) và 12 (phe Tống) rơi món 645.
    void help(const std::string& more={}){
        helped=true;keys=more;d->base.npc_spots.push_back({kField,2965,{500,300}});d->drops[645]={11,12};
        d->defs[0].foes.push_back({11,{340,600},20,false,0});d->defs[0].foes.push_back({12,{600,340},10,false,0});make(true);heart(10,55);
    }
    void person(I id,int camp,int px,int py,I hp=100){
        w.receiver.world.character.peers[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{13,{I(px)}},{14,{I(py)}},{16,{hp}},{51,{I(camp)}}});
    }
    void alone(){w.receiver.world.character.peers.clear();}
    std::string battles(const c::QuestDef& q){return io([&](auto& i){return x->battles(q,i);});}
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
// Đòi dọn túi trước giờ báo danh (KiemTheMobile#520). Trận 11 giờ, báo danh từ 10:50.
void tidies(){
    const auto asks=[](Rig& r,I hour,I minute){r.w.now+=600;r.heart(hour,minute);return r.x->bag_slots();};
    Rig r;r.set(25,a::kSongJinBagSlots-1);
    check(asks(r,10,39)==0,"còn sớm: không đòi");
    check(asks(r,10,40)==a::kSongJinBagSlots&&!r.ready(),"mười phút trước giờ báo danh: đòi dọn, chưa đi");
    check(asks(r,10,50)==a::kSongJinBagSlots&&asks(r,11,5)==a::kSongJinBagSlots&&!r.ready(),"trong giờ vào trận vẫn thiếu ô: đòi tiếp");
    check(asks(r,11,10)==0,"hết giờ vào trận: thôi");
    (void)asks(r,10,45);r.set(25,a::kSongJinBagSlots);check(asks(r,10,45)==0&&asks(r,10,55)==0&&r.ready(),"đủ ô: không đòi nữa, tới giờ thì đi");
    r.set(25,a::kSongJinBagSlots-1);check(asks(r,10,45)>0,"lại thiếu");
    r.set(4,0);check(asks(r,10,45)==0,"chưa vào phái: không đòi");r.set(4,3);
    r.set(5,95);check(asks(r,10,45)==0,"không có trận cho cấp này: không đòi");r.set(5,57);
    r.config(false);check(asks(r,10,45)==0,"tắt: không đòi");r.config(true);
    check(asks(r,10,45)>0,"bật lại thì đòi");r.x->interrupted({});check(r.x->bag_slots()==0,"mất kết nối: thôi");
    Rig closed(true,false);closed.set(25,1);check(asks(closed,10,45)==0,"không có cửa báo danh: không đòi");
    Rig in;in.set(25,1);check(asks(in,10,55)>0,"trước khi vào");in.enter();check(asks(in,11,0)==0,"đang trong trận: không đòi");
    in.land(kTown,200,200);check(asks(in,11,5)==0&&asks(in,16,45)==0,"đã xong trận này, đủ số trận hôm nay: không đòi");
    Rig two;two.keys=R"(,"song_jin_per_day":2)";two.config(true);two.enter();two.land(kTown,200,200);two.set(25,1);
    check(asks(two,11,5)==0&&asks(two,16,45)==a::kSongJinBagSlots,"còn lượt: trận vừa xong không đòi, trước trận sau thì đòi");
    Rig full;full.help();full.errand.wanted={0,false,645,2};full.set(25,a::kSongJinBagSlots+1);check(asks(full,10,45)==a::kSongJinBagSlots+2,"thiếu hai lệnh bài: đòi thêm hai ô");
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
// Trận thật 11 giờ ngày 02/01/2027 ở map 1641 (KiemTheMobile#506).
void stranded(){
    // 200144: ngã lúc một chiêu còn chờ trả lời. Chiêu đó chiếm ý định duy nhất nên phải đóng nó rồi mới bấm hồi sinh.
    Rig r;r.enter(350,350);r.fighting(2000);(void)r.tick(2);r.duel.owed=3;r.set(16,0);(void)r.tick(2);
    check(r.count(50011)==0&&r.duel.owed==1,"chiêu chưa đóng: làm nốt, chưa bấm");
    (void)r.tick(3);check(r.count(50011)==1,"đóng xong thì bấm hồi sinh");
    // 200162: đứng ở cổng mà server không cho qua, vì chỗ bot tin khác chỗ server giữ.
    Rig g;g.enter(150,100);g.fighting(2600);(void)g.tick(2);check(g.count(123)==2,"xin qua cổng");
    for(int i=0;i<4;++i){g.fighting(2590-i);(void)g.tick(3);}
    check(g.mover.goals.size()&&g.mover.goals.back().at.x==100,"hai lần không qua: về NPC của phe để đi lại");
    g.set(13,100);g.fighting(2500);(void)g.tick(3);check(g.mover.goals.back().at.x==150,"rồi ra cổng lại");
    // 200146: sau bảng hết trận server không gửi gì nữa.
    Rig q;q.enter(350,350);q.fighting(20,300);(void)q.tick(2);q.board("Tống Kim Công Báo","Chiến trường đã kết thúc!",300);
    q.duel.owed=30;const auto trips=q.mover.goals.size();(void)q.tick(80);
    check(q.mover.goals.size()>trips&&q.mover.goals.back().at.x==100,"im hơn 20 giây vẫn về NPC để rời trận");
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
c::QuestDef letter(){c::QuestDef q;q.id=8017;q.finish_map=1635;q.finish_npc=2965;q.target_items={{2947,1}};return q;}
c::QuestDef token(){c::QuestDef q;q.id=8009;q.finish_map=-2;q.finish_npc=2965;q.target_items={{645,2}};return q;}
// Còn trận nào làm được nhiệm vụ Thương Hội không (KiemTheMobile#466).
void battles(){
    Rig r;check(r.battles(letter()).empty(),"chưa nối Thương Hội");r.help();
    check(r.battles(letter())=="trận Tống Kim 11 giờ"&&r.battles(token())=="trận Tống Kim 11 giờ","còn trận hôm nay");
    r.heart(23,0);check(r.battles(letter())=="trận Tống Kim 11 giờ ngày mai","hết trận hôm nay: mai");
    r.heart(23,0,kWednesday+4);check(r.battles(letter()).empty(),"tối Chủ nhật: không còn");r.heart(10,55,kWednesday+5);
    c::QuestDef other=token();other.target_items={{489,1}};check(r.battles(other).empty(),"món không rơi trong trận");
    r.keys=R"(,"song_jin_loot":false)";r.config(true);check(r.battles(token()).empty()&&!r.battles(letter()).empty(),"không nhặt thì không kiếm được lệnh bài, thư vẫn giao được");
    r.keys=R"(,"loot":false)";r.config(true);check(r.battles(token()).empty(),"khóa loot tắt cũng vậy");r.keys.clear();
    r.config(false);check(r.battles(letter()).empty(),"Tống Kim tắt");r.config(true);
    r.d->base.npc_spots.pop_back();check(r.battles(letter()).empty(),"map trận không có NPC");
    Rig full;full.help();full.errand.wanted={0,false,645,2};full.set(25,8);check(!full.ready(),"thiếu hai lệnh bài thì cần thêm hai ô");full.set(25,9);check(full.ready(),"đủ chín ô thì vào");
}
// Giao thư ở giữa bản đồ.
void errands(){
    Rig r;r.help();r.errand.wanted={2965,true};r.enter(350,350);
    r.board("Chiến trường sẽ bắt đầu sau:","TIME|300");(void)r.tick(4);check(r.mover.goals.empty()&&!r.errand.visits,"chờ trận mở: không đi");
    r.mover.walk=true;r.fighting(2600);(void)r.tick(3);
    check(r.mover.goals.back().at.x==500&&r.mover.goals.back().map==kField&&!r.duel.open,"ra cổng rồi, đường vắng: tới NPC, không đánh");
    r.person(50,20,400,300);r.fighting(2590);(void)r.tick();check(r.mover.cancels>0,"có người phe kia tới gần: dừng chân");
    r.mover.walk=false;(void)r.tick(2);check(r.duel.open,"đánh người đó");
    r.alone();r.person(50,20,5000,300);r.person(51,20,5000,300);(void)r.tick(2);check(r.duel.open,"phe kia đông hơn: chờ, đánh tiếp");
    r.person(60,10,360,360);r.mover.walk=true;const auto trips=r.mover.goals.size();(void)r.tick(2);check(r.mover.goals.size()>trips&&!r.duel.open,"có đồng đội: đi tiếp");
    // Ngã rồi đi lại.
    r.set(16,0);(void)r.tick(2);check(r.errand.leaves>0,"ngã: thôi việc");
    r.mover.walk=false;r.set(16,100);r.set(13,100);r.set(14,100);r.fighting(2500);(void)r.tick(8);check(r.mover.goals.back().at.x==150,"sống lại: ra cổng");
    r.set(13,350);r.set(14,350);r.mover.walk=true;(void)r.tick(8);r.fighting(2400);(void)r.tick(3);check(r.mover.goals.back().at.x==500,"đi lại");
    // Tới nơi: gọi visit tới khi xong, kể cả có người tới gần.
    r.set(13,500);r.set(14,300);r.mover.walk=false;(void)r.tick(3);check(r.errand.visits>0,"tới nơi thì nói chuyện");
    r.person(50,20,510,300);const auto seen=r.errand.visits;(void)r.tick(2);check(r.errand.visits==seen+2&&!r.duel.open,"đang nói chuyện thì nói cho xong");
    r.errand.result=c::TickResult::done;r.errand.wanted={};(void)r.tick(2);check(r.duel.open,"xong thì đánh");
    const auto done=r.errand.visits;r.fighting(2300);(void)r.tick(5);check(r.errand.visits==done,"không tới lại");
    // Hết trận giữa lúc nói chuyện.
    r.alone();r.errand.wanted={2965,true};r.errand.result=c::TickResult::working;r.fighting(2200);(void)r.tick(3);check(r.errand.visits>done,"lại có thư");
    const auto leaves=r.errand.leaves;r.board("Tống Kim Công Báo","Chiến trường đã kết thúc!",5);(void)r.tick(2);check(r.errand.leaves==leaves+1,"hết trận: thôi");
    Rig n;n.help();n.errand.wanted={2965,true};n.enter(500,300);n.errand.result=c::TickResult::idle;n.fighting(2600);(void)n.tick(4);
    check(n.errand.visits==1&&n.duel.open,"NPC không cho: thôi tới hết trận, đánh như thường");
    Rig b;b.help();b.errand.wanted={2965,true};b.enter(350,350);b.fighting(2600);(void)b.tick(8);check(b.duel.open&&!b.errand.visits,"đi mãi không tới gần thêm: thôi, đánh như thường");
    Rig s;s.help();s.errand.wanted={2965,true};s.enter(500,300);s.fighting(2600);(void)s.tick(2);s.errand.result=c::TickResult::done;
    for(int i=0;i<30;++i){s.fighting(2500-i);(void)s.tick();}check(s.errand.visits<12&&s.duel.open,"xong mà việc vẫn còn: không quay vòng mãi");
}
// Lệnh bài và đồ rơi.
void loots(){
    Rig r;r.help();r.errand.wanted={0,false,645,2};r.enter(350,350);
    r.fighting(2600);(void)r.tick(2);
    check(r.duel.goals.back().hold.y==600&&r.duel.goals.back().prefer==std::vector<int>({11,12}),"tới chỗ quái rơi lệnh bài dù xa hơn, và ưu tiên nó");
    r.looter.ground={{70,7,{360,350}},{71,645,{500,350}},{72,645,{350,1200}}};r.person(50,20,400,350);(void)r.tick(3);
    check(r.looter.taken.empty(),"có người phe kia ở gần: không nhặt");
    r.alone();(void)r.tick();check(r.looter.taken==std::vector<I>{71},"món còn thiếu trước, dù xa hơn");
    const auto fights=r.duel.goals.size();(void)r.tick(2);check(r.duel.goals.size()==fights,"đang nhặt thì chưa đánh");
    r.person(50,20,400,350);(void)r.tick();check(r.looter.stops==1&&r.duel.goals.size()>fights,"có người tới: bỏ món, đánh người đó");
    r.alone();r.looter.ground={{70,7,{360,350}}};r.set(25,9);(void)r.tick(2);check(r.looter.taken.size()==1,"món thường: phải chừa ô nhận thưởng và ô cho lệnh bài");
    r.set(25,10);(void)r.tick();check(r.looter.taken.back()==70,"dư ô thì nhặt");
    const auto stops=r.looter.stops;r.board("Tống Kim Công Báo","Chiến trường đã kết thúc!",5);(void)r.tick(2);check(r.looter.stops>stops&&!r.looter.busy,"hết trận: thôi nhặt");
    for(const std::string key:{"song_jin_loot","loot"}){
        Rig off;off.help(",\""+key+"\":false");off.errand.wanted={0,false,645,2};off.enter(350,350);off.looter.ground={{71,645,{360,350}}};off.fighting(2600);(void)off.tick(5);
        check(off.looter.taken.empty()&&off.duel.goals.back().prefer.empty(),key+" tắt: không nhặt, không tìm lệnh bài");
    }
    // Quá sức: thôi, và nhớ qua lần khởi động lại.
    Rig h;h.help();h.errand.wanted={0,false,645,2};h.enter(350,350);h.duel.tallies[11]={2,0};h.fighting(2600);(void)h.tick(2);
    check(h.duel.goals.back().prefer.empty()&&h.battles(token()).empty(),"bỏ hai con mà chưa hạ được con nào: thôi");
    const auto kept=h.x->memory();check(kept.starts_with("2 "),"trí nhớ bản 2");
    h.make(true);h.heart(12,0);check(h.io([&](auto& i){return h.x->recall(kept,i);})&&h.x->memory()==kept&&h.battles(token()).empty()&&!h.battles(letter()).empty(),"khởi động lại vẫn nhớ, thư thì không liên quan");
    h.set(5,58);check(!h.battles(token()).empty(),"lên cấp thì thử lại");h.set(5,57);h.heart(10,55,kWednesday+7);check(!h.battles(token()).empty(),"tuần mới thì thử lại");
    check(!h.io([&](auto& i){return h.x->recall("2 5 0 -1 1 645",i);}),"trí nhớ thiếu thì bỏ");
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"off",&off},{"when",&when},{"tidies",&tidies},{"registers",&registers},{"battle",&battle},{"switched-off",&switched_off},{"silence",&silence},{"blocked-spots",&blocked_spots},{"stranded",&stranded},{"battles",&battles},{"errands",&errands},{"loots",&loots}})
        try{run();std::cerr<<"song-jin "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"song-jin "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cerr<<"song-jin checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
