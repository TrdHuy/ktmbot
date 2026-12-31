// Hoạt động "faction_battle" (KiemTheMobile#391, AGENTS.md mục "Thi đấu môn phái") với Mover, Duelist giả: đứng chờ giờ mở, báo danh, giao phép đánh, thôi
// đánh, ngã, nhận thưởng, công tắc tắt. Mã map, NPC, lựa chọn chỉ là dữ liệu test.
#include "../contract/faction_battle.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
namespace a=ktmbot::gameplay::activities;
namespace {
constexpr int kSchool=57,kArena=243,kMaster=3003,kActor=900,kFaction=3;
constexpr I kTuesday=739978;   // 29/12/2026: ngày server báo thật, đếm từ 1/1/0001
constexpr I kMinute=60000,kHour=60*kMinute,kDay=24*kHour;
struct Land final : c::GameData {
    Data base;std::optional<c::FactionBattleDef> def;
    const std::string& source_sha()const override{return base.sha;}
    const c::MapInfo* map(int id)const override{return base.map(id);}
    std::vector<c::NpcSpot> npcs(int npc)const override{return base.npcs(npc);}
    const std::vector<c::Gate>& gates()const override{return base.gate_list;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return base.basic_attack();}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::optional<c::FactionBattleDef> faction_battle()const override{return def;}
    std::vector<int> boxes_with(int item)const override{return item==338?std::vector<int>{335}:item==339?std::vector<int>{336}:std::vector<int>{};}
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
    explicit Rig(bool on=true){
        w.schema=schema();w.receiver.context.active=true;
        d->base.add_map(kSchool);d->base.add_map(kArena).type="factionbattle";
        d->base.npc_spots={{kSchool,kMaster,{200,200}},{kArena,a::kChampionFlagNpc,{600,600}}};
        c::FactionBattleDef def;
        def.min_level=50;def.max_players=200;def.days={2,5};def.open={20,0};def.register_ms=200000;def.award_ms=300000;
        def.maps={{kFaction,kArena},{4,244}};def.doors={{kMaster,kSchool,kFaction,{7,103}},{3004,58,4,{7,103}}};
        d->def=def;
        w.bind(kSchool,200,200,{},57,kFaction);w.receiver.world.team.bind(-1,0);
        make(on);heart(20,1);
    }
    template<class F> auto io(F&& f){return w.with(std::forward<F>(f));}
    void make(bool on){x=a::make_faction_battle(d,{mover,duel});config(on);x->set_active(true);}
    void config(bool on){x->set_behavior_config(fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000,"activity_faction_battle":)")+(on?"true":"false")+"}"));}
    void set(int tag,I value){w.receiver.world.character.role.set(tag,value);}
    void feed(int command,s::Bytes body){
        s::Frame f{command,std::move(body)};auto ev=w.receiver.world.receive(f,w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){x->observe(f,ev,io);return 0;});
    }
    void text(int command,const std::string& body){feed(command,s::Bytes(body.begin(),body.end()));}
    void heart(I hour,I minute,I day=kTuesday){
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
    void board(const std::string& name,const std::string& detail){w.message(*x,50061,"g2_c_event_notification",{{1,{name}},{2,{detail}},{3,{s::List{}}}});}
    void land(int map,int px,int py){
        text(162,"17:"+std::to_string(map)+":"+std::to_string(px)+":"+std::to_string(py)+":0:0");
        const auto before=count(123);(void)tick();check(count(123)==before+1,"trả lời 162 ngay trong nhịp");
        w.message(*x,123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(map)}},{4,{I(px)}},{5,{I(py)}},{6,{I(0)}},{7,{I(-1)}},{8,{I(0)}}});
    }
    void enter(){land(kArena,300,300);check(at()==kArena&&io([&](auto& i){return x->unfinished(i);}),"đã vào đấu trường");}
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
    for(int minute=0;minute<4;++minute){r.heart(20,minute);(void)r.tick(5);check(r.idle_everywhere(),"tắt thì không báo có hẹn, không giữ chỗ suốt giờ báo danh");}
    r.heart(19,56);(void)r.tick(5);check(r.idle_everywhere(),"cả lúc đi trước giờ mở");
    check(r.w.sent.empty()&&r.mover.goals.empty()&&r.duel.goals.empty(),"tắt thì không gửi gói nào, không đi đâu");
}
// Món cho Thương Hội (KiemTheMobile#388): mở được từ rương của trận, khi hôm nay hoặc ngày mai còn kỳ.
void gives(){
    Rig r;const auto asks=[&](int item){return r.io([&](auto& i){return r.x->gives(item,i);});};
    check(asks(338)=="Thi đấu môn phái"&&asks(339).empty()&&asks(1).empty(),"chỉ món trong rương của trận");
    r.heart(10,0);check(!asks(338).empty(),"chiều nay còn kỳ");
    r.heart(21,0);check(asks(338).empty(),"kỳ hôm nay đã đóng, mai không có");
    r.heart(10,0,kTuesday+2);check(!asks(338).empty(),"thứ Năm: mai có kỳ");
    r.heart(10,0);r.set(5,49);check(asks(338).empty(),"thiếu cấp");r.set(5,57);
    r.x->set_behavior_config(fixture::behavior(R"({"activity_faction_battle":true,"use_rewards":false})"));check(asks(338).empty(),"không mở rương thì không có món");
}
void when(){
    Rig r;check(r.ready(),"đang báo danh thì đi");
    r.heart(19,56);check(r.ready(),"đi trước giờ mở");
    r.heart(19,50);check(!r.ready(),"còn sớm");
    r.heart(20,1,kTuesday+1);check(!r.ready(),"thứ Tư không có thi đấu");
    r.heart(20,1,kTuesday+3);check(r.ready(),"thứ Sáu thì có");
    r.heart(20,1);r.set(5,49);check(!r.ready(),"thiếu cấp");r.set(5,57);
    r.set(4,9);check(!r.ready(),"phái này không có chỗ báo danh");
}
void registers(){
    Rig r;r.npc(kActor,kMaster,200,200);
    r.heart(19,58);(void)r.tick(6);check(r.w.sent.empty()&&r.x->status().busy==false,"đứng cạnh Chưởng môn, chưa tới giờ mở thì không bấm");
    r.heart(20,0);r.w.receiver.world.team.bind(5,17);(void)r.tick(4);check(r.w.sent.empty(),"đang có đội: không bấm, không rời đội");
    r.w.receiver.world.team.bind(-1,0);(void)r.tick(2);check(r.count(50004)==1,"mở hội thoại");
    r.dialog({-3,-7,-2});(void)r.tick(3);check(r.count(50006)==1&&r.last_choice()==-7,"trang đầu");
    r.dialog({-103,-2});(void)r.tick(3);check(r.count(50006)==2&&r.last_choice()==-103,"rồi báo danh");
    r.dialog({-2},"Chưa tới giờ");(void)r.tick(3);const auto sent=r.w.sent.size();
    (void)r.tick(5);check(r.w.sent.size()==sent,"bị từ chối: chờ, không bấm dồn");
    (void)r.tick(16);check(r.count(50004)==2,"rồi hỏi lại từ đầu");
    r.dialog({-3,-2});(void)r.tick(3);check(r.count(50006)==2,"hội thoại không đưa ra lựa chọn của mình thì không bấm mò");
    r.enter();r.land(kSchool,200,200);check(r.idle_everywhere(),"kỳ này đã vào, không vào lại");
    const auto kept=r.x->memory();r.make(true);r.heart(20,2);
    check(r.io([&](auto& i){return r.x->recall(kept,i);})&&!r.ready(),"khởi động lại vẫn nhớ");
}
void battle(){
    Rig r;r.enter();
    for(const char* name:{"Pk tự do bắt đầu sau :","Thời gian tìm cờ :","Tỉ thí sẽ bắt đầu sau:","Thời gian đấu loại trực tiếp"}){r.board(name,"TIME|40");(void)r.tick(3);}
    check(r.duel.goals.empty(),"chờ, nghỉ, tìm cờ, người khác đấu: không giao phép đánh");
    r.board("Vòng PK Hỗn Chiến","TIME|60");(void)r.tick();
    check(!r.duel.goals.empty()&&r.duel.goals.back().event==a::kFactionBattleEvent&&r.duel.goals.back().map==kArena,"hỗn chiến: đánh");
    check(r.duel.goals.back().until_ms<=r.w.now+g::kDuelLeaseMs,"phép ngắn hạn");
    r.set(16,0);(void)r.tick(2);check(!r.duel.open&&r.count(50011)==1,"ngã: thôi đánh, bấm về một lần");
    r.set(16,100);r.board("Vòng PK Hỗn Chiến","TIME|30");(void)r.tick(8);check(r.duel.open,"sống lại thì đánh tiếp");
    r.board("Vòng PK Hỗn Chiến","Kết Thúc Hỗn Chiến");check(!r.duel.open,"hết vòng: thôi đánh ngay khi nghe bảng");
    r.board("Thời gian tỉ thí còn:","TIME|50");(void)r.tick(2);check(r.duel.open,"đấu cặp: đánh");
    r.board("Thời gian nhận thưởng:","TIME|300");check(!r.duel.open,"hết trận: thôi đánh");
    r.npc(kActor,a::kChampionFlagNpc,600,600);r.set(13,600);r.set(14,600);(void)r.tick(3);
    r.dialog({-3,-4});(void)r.tick(3);check(r.last_choice()==-3,"thưởng quán quân trước");
    r.board("Thời gian nhận thưởng:","TIME|290");(void)r.tick(4);r.dialog({-4});(void)r.tick(3);check(r.last_choice()==-4,"rồi thưởng thường");
    const auto sent=r.w.sent.size();
    for(int i=0;i<4;++i){r.board("Thời gian nhận thưởng:","TIME|200");(void)r.tick(6);}
    check(r.w.sent.size()==sent,"nhận xong thì đứng chờ");
    r.land(kSchool,200,200);check(r.idle_everywhere(),"server đưa ra thì xong");
}
void looking_for_people(){
    Rig r;r.d->def->spawns={{100,100},{1000,1000},{1900,1900}};r.make(true);r.heart(20,1);r.enter();
    r.set(13,100);r.set(14,100);r.board("Vòng PK Hỗn Chiến","TIME|60");(void)r.tick(2);
    auto hold=[&]{const auto h=r.duel.goals.back().hold;return std::pair<int,int>{h.x,h.y};};
    const std::pair<int,int> middle{1000,1000},none{0,0};
    check(hold()==middle,"hỗn chiến: về giữa khu thả người để gặp nhau");
    r.board("Vòng PK Hỗn Chiến","TIME|50");(void)r.tick(8);check(hold()==middle,"chưa tới nơi thì vẫn đi tới đó");
    r.set(13,1000);r.set(14,1000);
    for(int i=0;i<4;++i){r.board("Vòng PK Hỗn Chiến","TIME|"+std::to_string(40-i));(void)r.tick(8);}
    check(hold()!=middle,"tới nơi mà vắng lâu thì sang chỗ khác");
    r.board("Thời gian đấu loại trực tiếp","TIME|60");(void)r.tick(2);
    r.set(13,5000);r.set(14,5000);r.board("Thời gian tỉ thí còn:","TIME|50");(void)r.tick(2);
    check(hold()==none,"đấu cặp ở lôi đài: không bỏ đi tìm");
}
void switched_off(){
    Rig r;r.enter();r.board("Vòng PK Hỗn Chiến","TIME|60");(void)r.tick(2);check(r.duel.open,"đang đánh");
    r.config(false);const auto given=r.duel.goals.size();const auto sent=r.w.sent.size();
    for(int i=0;i<10;++i){r.board("Vòng PK Hỗn Chiến","TIME|"+std::to_string(50-i));(void)r.tick(2);}
    check(!r.duel.open&&r.duel.goals.size()==given&&r.w.sent.size()==sent,"tắt giữa trận: thôi đánh, đứng chờ server đưa ra");
}
void silence(){
    Rig r;r.enter();r.board("Vòng PK Hỗn Chiến","TIME|60");(void)r.tick(2);check(r.duel.open,"đang đánh");
    (void)r.tick(40);check(!r.duel.open,"bảng thông tin im quá lâu: không chắc thì không đánh");
    r.board("Tống Kim Công Báo","TIME|60");(void)r.tick();check(!r.duel.open,"bảng lạ: không đánh");
    Rig m;m.enter();m.board("Vòng PK Hỗn Chiến","TIME|60");(void)m.tick(2);m.x->interrupted({});
    check(!m.duel.open,"mất kết nối: thôi đánh");
}
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"off",&off},{"when",&when},{"gives",&gives},{"registers",&registers},{"battle",&battle},{"looking",&looking_for_people},{"switched-off",&switched_off},{"silence",&silence}})
        try{run();std::cerr<<"faction-battle "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"faction-battle "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cerr<<"faction-battle checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
