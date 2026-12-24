// make_survival: chính sách đã duyệt sai thì dừng; không có việc thì không giữ quyền điều khiển.
#include "../contract/survival.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;
    bool buy(const g::PurchaseGoal& p)override{goals.push_back(p);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
static const std::string sha(64,'f');
int main(){try{
    {
        MockMover m;MockBuyer b;MockClicks k;World w;auto s=g::survival::make_survival(policy(),std::make_shared<Data>(),{m,b,k});w.bind(6,1,1);
        check(w.tick(*s)==c::TickResult::idle&&!s->needs_control()&&w.sent.empty(),"không có chính sách thì không làm gì");
        s->set_behavior({});
    }
    for(const char* key:{"hunt-recovery","combat-potions","hunt-food","food-shop"}){
        auto p=policy();p[key]="sai";MockMover m;MockBuyer b;MockClicks k;World w;auto s=g::survival::make_survival(p,std::make_shared<Data>(),{m,b,k});w.bind(6,1,1);
        check(w.tick(*s)==c::TickResult::failed,std::string(key)+" sai thì dừng");
    }
    {   // Đang săn quái nhiệm vụ (focus từ chính tuyến) mà thiếu thức ăn: mua một mẻ ở Tửu Lầu qua Buyer.
        auto p=policy();
        p["hunt-food"]="buff 100020\nitem 128 100020 1 0 15 15 1800000 "+sha+"\nmap 35 128\n";
        p["food-shop"]="6 6782 128 821 201 -31 1 50 0 "+sha+" \"Thực phẩm\"\n";
        MockMover m;MockBuyer b;MockClicks k;World w;auto s=g::survival::make_survival(p,std::make_shared<Data>(),{m,b,k});
        w.bind(35,100,100);
        w.receiver.world.character.role.set(41,100);
        const g::ActivityFocus hunt{117,c::QuestTarget::kill_monster,0,false,33};
        s->set_focus(hunt);
        check(w.tick(*s)==c::TickResult::working&&s->needs_control(),"thiếu thức ăn thì nắm quyền");
        check(b.goals.size()==1&&b.goals[0].offer.item==128&&b.goals[0].count==5&&b.goals[0].offer.npc==6782,"mua đúng mẻ food_batch");
        MockBuyer b2;auto talk=g::survival::make_survival(p,std::make_shared<Data>(),{m,b2,k});
        check(w.tick(*talk)==c::TickResult::idle&&b2.goals.empty(),"không có nhiệm vụ săn thì không đi mua");
        auto done=hunt;done.ready=true;talk->set_focus(done);w.now+=1000;
        check(w.tick(*talk)==c::TickResult::idle&&b2.goals.empty(),"đủ tiến độ thì không đi mua");
        auto other=hunt;other.target=c::QuestTarget::talk;talk->set_focus(other);w.now+=1000;
        check(w.tick(*talk)==c::TickResult::idle&&b2.goals.empty(),"nhiệm vụ nói chuyện thì không đi mua");
        talk->set_focus(hunt);w.now+=1000;
        check(w.tick(*talk)==c::TickResult::working&&b2.goals.size()==1&&b2.goals[0].why=="supply task=117","săn quái thì mua, lý do có mã nhiệm vụ");
        check(!talk->region_entry(),"không hồi sinh thì không chờ chuyển vùng");
    }
    std::cout<<"gameplay-survival=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-survival=FAIL "<<e.what()<<"\n";return 1;}}
