// Tiêu chí xong của contract thú cưỡi cho module mount (AGENTS.md): quy tắc thuần, Rider thật với server giả giữ đúng luật
// 50046 (15 giây giữa hai lần đổi, từ chối thì im lặng). Mã ngựa trong test chỉ là dữ liệu giả.
#include "../contract/mount.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace m=ktmbot::gameplay::mount;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

struct Data final : c::GameData {
    std::string sha=std::string(64,'d');std::vector<c::Gate> none;std::map<int,c::ItemDef> list;
    Data(){for(auto [id,speed]:{std::pair{900,30},{901,50},{902,0}}){c::ItemDef d;d.id=id;d.genre=1;d.detail=12;d.ride_speed=speed;list[id]=d;}}
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int)const override{return nullptr;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
};

struct Bot {
    std::shared_ptr<Data> data=std::make_shared<Data>();
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000,server_last=0;
    bool needs_foot=false,act=true,mute=false,start_ok=true,send_ok=true;
    unsigned asked=0;
    std::vector<std::uint64_t> toggles;std::vector<std::string> befores;std::vector<c::ProtocolOutcome> closed;
    unsigned open=0;
    std::unique_ptr<g::Rider> r;
    explicit Bot(int horse=900,bool riding=false,const std::string& extra="{}"){
        receiver.context.active=true;
        receiver.world.bind({{1,{I(17)}},{5,{I(30)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{17,{I(100)}},
            {20,{I(100)}},{21,{I(100)}},{50,{I(riding?15:12)}},{54,{riding}}});
        wear(horse);
        r=m::make_rider(data,{[this](const c::GameIo&){++asked;return needs_foot;},[this]{return act;}});
        r->set_behavior_config(fixture::behavior(extra));
        packet(0);
    }
    ktmcore::state::Entity& role(){return receiver.world.character.role;}
    void wear(int horse){
        std::vector<s::Object> rows;
        if(horse)rows.push_back({{1,{I(9)}},{2,{I(horse)}},{3,{I(10)}},{7,{I(0)}},{9,{I(1)}},{11,{I(0)}}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& q,const std::string& b){
            if(!start_ok)return false;
            check(q.valid()&&q.capability_id=="mount.toggle"&&++open==1,"mỗi lúc một ý định mount.toggle");befores.push_back(b);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){--open;closed.push_back(o);return true;};
        const c::Send send=[&](int cmd,std::span<const std::uint8_t> body){
            if(!send_ok)return false;
            check(cmd==50046&&body.empty(),"chỉ gửi 50046 thân rỗng");toggles.push_back(now);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    void packet(int cmd){with([&](c::GameIo& io){r->observe({cmd,{}},{},io);return 0;});}
    // Server: đổi trạng thái như KT_TCPHandler_Action.cs, chỉ khi đủ 15 giây và có Mã bài; không thì im lặng.
    bool server_toggle(){
        if(mute||(server_last&&now-server_last<15000))return false;
        const bool on=!m::riding(receiver.world);
        server_last=now;role().set(50,on?15:12);
        const std::string text=std::string("17:")+(on?"1":"0");const s::Bytes body(text.begin(),text.end());
        (void)receiver.world.receive({50046,body},schema,true);
        packet(50046);return true;
    }
    c::TickResult tick(std::uint64_t step=100){now+=step;return with([&](c::GameIo& io){return r->tick(io);});}
    bool worth(double d){return with([&](c::GameIo& io){return r->worth_mounting(io,d);});}
    bool mount(){return with([&](c::GameIo& io){return r->mount(io);});}
    bool dismount(){return with([&](c::GameIo& io){return r->dismount(io);});}
    g::Footing footing(){return with([&](c::GameIo& io){return r->footing(io);});}
};
using F=g::Footing;
using P=c::RequestPhase;

static void rules(){
    // Tốc 12 → 15: 180 → 225 px/giây. 3 giây tiết kiệm ứng với 15 giây đi bộ = 2700 px.
    check(m::ride_pays({2700,180,225},{3000,false}),"đúng ngưỡng: đáng");
    check(!m::ride_pays({2600,180,225},{3000,false}),"dưới ngưỡng: không");
    // Cần đứng dưới đất: phải cưỡi ít nhất 15,5 giây = 3487,5 px để tới nơi xuống được ngay.
    check(!m::ride_pays({3400,180,225},{3000,true})&&m::ride_pays({3500,180,225},{3000,true}),"tới nơi phải hết khóa 15 giây");
    check(!m::ride_pays({9000,180,180},{500,false})&&!m::ride_pays({9000,0,225},{500,false})&&!m::ride_pays({0,180,225},{500,false}),
          "không nhanh hơn, không có tốc, không có quãng: không");
}
static void up_and_down(){
    Bot b;
    check(b.worth(6000)&&!b.worth(1000),"quãng dài thì lên, quãng ngắn thì không");
    check(b.footing()==F::ground&&b.mount()&&b.footing()==F::changing&&b.r->status().busy,"gửi 50046, chờ server");
    check(!b.mount()&&!b.dismount()&&b.toggles.size()==1,"đang chờ: không gửi thêm");
    check(b.befores[0].starts_with("want=1;riding=0;"),"before_state có trạng thái muốn");
    check(b.tick()==c::TickResult::working,"server chưa trả lời");
    check(b.server_toggle()&&b.tick()==c::TickResult::done&&b.closed.back().phase==P::confirmed&&b.closed.back().server_observed,"50046 về: confirmed");
    // Giãn 15 giây.
    check(b.footing()==F::locked&&!b.dismount()&&b.toggles.size()==1,"vừa lên: chưa xuống được");
    b.now+=14900;check(b.footing()==F::locked,"14,9 giây: còn khóa");
    b.now+=700;check(b.footing()==F::mounted&&b.dismount(),"hơn 15,5 giây: xuống được");
    check(b.server_toggle()&&b.tick()==c::TickResult::done&&b.footing()==F::ground,"đã xuống");
    check(!b.worth(60000)&&!b.mount(),"vừa xuống: chưa lên lại dù quãng rất dài");
    b.now+=15600;check(b.worth(60000)&&b.mount()&&b.server_toggle(),"hết khóa: lên lại, server nhận");
}
static void refused(){
    Bot b;b.mute=true;
    check(b.mount(),"gửi lệnh");
    c::TickResult r=c::TickResult::working;const auto sent=b.now;
    for(int i=0;i<40&&b.r->status().busy;++i){r=b.tick();check(r!=c::TickResult::failed,"im lặng không phải lỗi");}
    check(b.now-sent<=3100&&b.closed.size()==1&&b.closed[0].phase==P::indeterminate,"hết mount_reply_ms thì đóng, không giữ bot 15 giây");
    check(b.footing()==F::ground&&!b.worth(60000)&&!b.mount(),"bị từ chối: đi bộ tiếp, chưa thử lại");
    b.now=sent+15500;check(b.worth(60000)&&b.mount(),"15,5 giây sau lần gửi: thử lại");
    while(b.r->status().busy)b.tick();
    const auto second=b.toggles.back();
    b.now=second+16000;check(!b.worth(60000),"từ chối lần hai liên tiếp: chờ gấp đôi");
    b.now=second+31000;b.mute=false;
    check(b.mount()&&b.server_toggle()&&b.tick()==c::TickResult::done,"server cho: lên được");
    // Trả lời tới sau hạn: trạng thái theo server, lần sau không gửi nhầm chiều.
    Bot late;check(late.mount(),"gửi");while(late.r->status().busy)late.tick();
    check(late.server_toggle()&&late.footing()==F::locked&&!late.mount(),"xác nhận muộn: biết là đang cưỡi");
    // Nhật ký không nhận hoặc gửi hỏng: không treo.
    Bot closed_journal;closed_journal.start_ok=false;
    check(!closed_journal.mount()&&closed_journal.toggles.empty()&&!closed_journal.r->status().busy,"nhật ký từ chối: không gửi");
    Bot broken;broken.send_ok=false;
    check(!broken.mount()&&!broken.r->status().busy&&broken.open==0,"gửi hỏng: đóng ý định");
}
static void when_not(){
    check(!Bot(0).worth(60000),"chưa có ngựa: không lên");
    {Bot b(0);check(!b.mount()&&b.toggles.empty(),"chưa có ngựa: không gửi gì");}
    check(!Bot(902).worth(60000),"Mã bài không tăng tốc: không lên");
    check(!Bot(900,false,R"({"mount_use":false})").worth(60000),"mount_use tắt: không lên");
    check(!Bot(900,false,R"({"mount_min_gain_ms":20000})").worth(6000),"ngưỡng cao hơn: không lên");
    {Bot b(900,true,R"({"mount_use":false})");check(b.dismount(),"mount_use tắt mà đang cưỡi: vẫn xuống khi cần");}
    {Bot b;b.act=false;check(!b.worth(60000)&&!b.mount(),"đang bị khống chế: không gửi");}
    {Bot b;b.role().set(16,0);check(!b.worth(60000)&&!b.mount(),"đã chết: không gửi");}
    {   // Cần đánh dưới đất: vừa mất máu thì chưa lên; đánh được trên ngựa thì vẫn lên.
        Bot b;b.role().set(16,60);b.packet(45014);
        check(b.worth(60000),"đánh được trên ngựa: bị đánh vẫn lên");
        b.needs_foot=true;check(!b.worth(60000),"chiêu chính cần xuống ngựa: đang bị đánh thì không lên");
        b.now+=3100;check(b.worth(60000)&&!b.worth(3000),"yên 3 giây thì lên cho quãng đủ dài");
    }
    {Bot b;(void)b.worth(100);(void)b.worth(60000);check(b.asked==0,"chỉ hỏi Hunter khi câu trả lời đổi được quyết định");}
}
static void login_and_strip(){
    // Vào lại game khi đang cưỡi: mốc 15 giây của server ở RAM nên xuống được ngay.
    Bot b(900,true);
    check(b.footing()==F::mounted&&b.dismount()&&b.server_toggle()&&b.tick()==c::TickResult::done,"đang cưỡi từ trước: xuống ngay được");
    // Server tự cho xuống (tháo Mã bài) cũng ghi mốc 15 giây.
    Bot stripped(900,true);stripped.now+=60000;stripped.server_toggle();
    check(stripped.footing()==F::ground&&!stripped.worth(60000),"server tự cho xuống: chờ 15 giây mới lên lại");
    // Phiên kết thúc giữa lúc chờ.
    Bot cut;check(cut.mount(),"gửi");
    cut.with([&](c::GameIo& io){cut.r->interrupted(io.finish);return 0;});
    check(!cut.r->status().busy&&cut.closed.back().phase==P::indeterminate,"mất kết nối: đóng indeterminate, không gửi lại");
}
static void measured(){
    // Lần đầu ước 12 → 15,6; đo được 12 → 15 thì dùng số đo: 2650 px đủ ngưỡng theo ước lượng, không đủ theo số đo.
    Bot b;check(b.worth(2650),"ước lượng từ config");
    check(b.mount()&&b.server_toggle(),"lên");b.tick();b.now+=16000;check(b.dismount()&&b.server_toggle(),"xuống");b.tick();b.now+=16000;
    check(!b.worth(2650)&&b.worth(2750),"dùng tỉ lệ đo được");
    b.wear(901);check(b.worth(2650),"đổi ngựa khác: ước lại từ config");
}
int main(){try{
    rules();up_and_down();refused();when_not();login_and_strip();measured();
    std::cout<<"mount-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"mount-criteria=FAIL "<<e.what()<<"\n";return 1;}}
