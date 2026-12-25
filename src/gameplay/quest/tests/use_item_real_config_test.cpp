// Tiêu chí xong của contract dùng vật phẩm tại chỗ trên config server thật (AGENTS.md mục "Dùng vật phẩm tại chỗ"):
// GameData nạp từ thư mục resources/Config (tham số hoặc KTMBOT_SERVER_CONFIG), không có thì thoát 77 (CTest ghi bỏ qua).
// Ca chạy thật KiemTheMobile#238: bot cấp 34 có phái đứng cạnh Đường Phi (493, map 63), đang làm 236 tiến độ 0, túi có một
// Trang Sách 1702. Chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_USE_ITEM_CRITERIA).
#include "../contract/quest.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <cstdlib>
#include <filesystem>
using namespace t;
namespace g=ktmbot::gameplay;

static std::shared_ptr<const c::BehaviorConfig> cfg(){
    return fixture::behavior(R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,)"
        R"("max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10,"npc_probe_attempts":0})");
}
struct MockHunter final : g::Hunter {
    bool hunt(const g::HuntGoal&)override{return true;}
    void stop()override{}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 3;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};

int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    try{
    std::string error;
    const auto data=ktmbot::gamedata::load_game_data(root,error);
    check(bool(data),"nạp config thật: "+error);
    const auto* q=data->quest(236);
    check(q&&q->target==c::QuestTarget::use_item&&q->finish_npc==493,"nhiệm vụ 236 trong config");
    c::Point spot{};bool found=false;
    for(const auto& n:data->npcs(493))if(n.map==63){spot=n.at;found=true;}
    check(found,"Đường Phi 493 đặt ở map 63");

    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;World w;
    auto quest=g::quest::make_main_quest(data,{mover,hunter,buyer,builder,clicks});
    quest->set_behavior_config(cfg());
    w.bind(63,spot.x,spot.y,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(236)}},{3,{I(0)}}}}},34,3);
    auto schema=s::build_schema({{"cs_spr_use_goods","int *int",{}}});check(bool(schema),"schema thử");w.schema=*schema;
    check(w.receiver.world.goods.storage.replace(0,{s::Object{{1,{I(7001)}},{2,{I(1702)}},{3,{I(-1)}},{4,{I(0)}},
        {7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"túi có Trang Sách");
    for(int i=0;i<4;++i)w.tick(*quest);
    std::cout<<"use-item real config: sent="<<w.sent.size()<<" reason="<<quest->status().reason<<"\n";
    check(w.sent==std::vector<int>{160},"cạnh Đường Phi: dùng Trang Sách (gửi 160 một lần)");
    check(w.receiver.world.goods.storage.replace(0,{}),"server xóa Trang Sách khỏi túi");
    ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,236,1,0,0};
    w.observe(*quest,139,ev);w.tick(*quest);
    check(!quest->status().busy,"server báo tiến độ 1/1: xác nhận");
    auto f=quest->focus();check(f&&f->task==236&&f->ready,"đủ tiến độ, về trả Đường Phi");
    std::cout<<"module-gameplay-quest-use-item-real-config=PASS checks="<<checks<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}
