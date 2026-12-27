// Tiêu chí xong của contract thú cưỡi cho Mover (AGENTS.md mục "Thú cưỡi"): hỏi Rider trước mỗi chặng, chờ Rider xong mới đi,
// đang đi mà thành đáng cưỡi thì dừng rồi lên ngựa, tính cả quãng các map sau. Rider giả.
#include "../contract/movement.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;

struct FakeRider final : g::Rider {
    g::Footing foot=g::Footing::ground;bool worth=false,accept=true;
    std::vector<double> asked;unsigned mounts=0;
    g::Footing footing(const c::GameIo&)const override{return foot;}
    bool worth_mounting(const c::GameIo&,double d)const override{const_cast<FakeRider*>(this)->asked.push_back(d);return worth&&foot==g::Footing::ground;}
    bool mount(c::GameIo&)override{if(!accept)return false;++mounts;foot=g::Footing::changing;return true;}
    bool dismount(c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {foot==g::Footing::changing,"giả"};}
};
static void open_map(Data& d,int id){
    auto& m=d.add_map(id);m.width=9600;m.height=3200;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);
}
struct Fixture {
    FakeRider rider;World w;std::unique_ptr<g::Mover> m;std::shared_ptr<Data> d=std::make_shared<Data>();
    Fixture(){
        auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
                                     {"sprite_stop_move","int int int long int int",{}}});
        check(bool(schema),"schema");w.schema=*schema;w.receiver.context.active=true;
        open_map(*d,51);open_map(*d,52);
        d->gate_list.push_back({51,7,{3000,1000},60,52,{1000,1000}});
        w.receiver.world.bind({{1,{I(17)}},{5,{I(21)}},{12,{I(51)}},{13,{I(1000)}},{14,{I(1000)}},{15,{I(0)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(12)}},{51,{I(1)}}});
        m=g::movement::make_mover(d,{&rider});m->set_behavior_config(fixture::behavior("{}"));
    }
    long moves()const{return std::count(w.sent.begin(),w.sent.end(),107);}
    void ride(){rider.foot=g::Footing::locked;w.receiver.world.character.role.set(50,15);}
};
int main(){try{
    {   // Lên ngựa trước khi gửi C107, giữ mục tiêu, đi với tốc mới.
        Fixture f;f.rider.worth=true;
        check(f.m->go({51,{4600,1000},0,"xa"})&&f.w.tick(*f.m)==c::TickResult::working,"nhận đích");
        check(f.rider.mounts==1&&f.moves()==0&&f.m->status().busy&&!f.m->walking(),"lên ngựa trước, chưa đi, Mover vẫn bận");
        check(std::abs(f.rider.asked.at(0)-3600)<60,"hỏi theo cả quãng đường");
        check(f.w.tick(*f.m)==c::TickResult::working&&f.moves()==0&&f.rider.mounts==1,"server chưa trả lời: chưa đi, không hỏi lại");
        f.ride();f.w.tick(*f.m);
        check(f.moves()==1&&f.m->walking(),"lên xong thì đi");
        for(int i=0;i<27;++i)f.w.tick(*f.m,600);   // 3600 px / (15 × 15) = 16 giây
        check(f.m->arrived()&&f.w.confirmed==1&&f.w.rejected==0,"thời gian đi tính theo tốc cưỡi");
    }
    {   // Rider không gửi được, hoặc không đáng: đi bộ ngay trong nhịp đó.
        Fixture f;f.rider.worth=true;f.rider.accept=false;
        check(f.m->go({51,{4600,1000},0,"xa"}),"nhận đích");f.w.tick(*f.m);check(f.moves()==1,"không lên được: đi bộ");
        Fixture near;check(near.m->go({51,{1300,1000},0,"gần"}),"nhận đích");near.w.tick(*near.m);
        check(near.moves()==1&&near.rider.mounts==0,"gần: đi bộ");
    }
    {   // Đang đi mà vừa hết khóa: C413, lên ngựa, đi tiếp từ chỗ đang đứng tới đúng đích cũ.
        Fixture f;check(f.m->go({51,{4600,1000},0,"xa"}),"nhận đích");f.w.tick(*f.m);
        check(f.moves()==1,"đi bộ trước");f.w.tick(*f.m,2000);
        const auto left=f.rider.asked.back();
        check(std::abs(left-(3600-360))<60,"hỏi theo phần đường còn lại");
        f.rider.worth=true;f.w.tick(*f.m,600);
        check(std::count(f.w.sent.begin(),f.w.sent.end(),413)==1&&f.w.outcomes.size()==1&&
              f.w.outcomes[0].phase==c::RequestPhase::superseded&&f.m->status().busy,"dừng như client, chặng cũ superseded");
        f.w.tick(*f.m,100);check(f.rider.mounts==1&&f.moves()==1,"lên ngựa");
        f.ride();f.w.tick(*f.m,100);check(f.moves()==2,"đi tiếp");
        for(int i=0;i<30&&!f.m->arrived();++i)f.w.tick(*f.m,600);
        check(f.m->arrived()&&f.w.receiver.world.character.role.number(13)==4600,"tới đúng đích cũ");
    }
    {   // Dừng được nhưng Rider không gửi được: đi bộ tiếp, không dừng lại liên tục.
        Fixture f;check(f.m->go({51,{4600,1000},0,"xa"}),"nhận đích");f.w.tick(*f.m);
        f.rider.worth=true;f.rider.accept=false;
        for(int i=0;i<8;++i)f.w.tick(*f.m,600);
        check(std::count(f.w.sent.begin(),f.w.sent.end(),413)==1&&f.moves()==2,"chỉ dừng một lần trong 5 giây");
    }
    {   // Qua cổng: quãng tính gồm phần ở map sau (từ cửa ra tới đích).
        Fixture f;check(f.m->go({52,{4000,1000},0,"map sau"}),"nhận đích map khác");f.w.tick(*f.m);
        check(f.rider.asked.at(0)>2000+3000-150&&f.rider.asked.at(0)<2000+3000+60,"2000 px tới cổng và 3000 px sau cổng: "+std::to_string(f.rider.asked.at(0)));
    }
    {   // Đổi ý khi đang chờ lên ngựa: hủy hoặc đích mới đều được, không kẹt bận.
        Fixture f;f.rider.worth=true;check(f.m->go({51,{4600,1000},0,"xa"}),"nhận đích");f.w.tick(*f.m);
        f.m->cancel();check(!f.m->status().busy&&f.w.tick(*f.m)==c::TickResult::idle&&f.moves()==0,"hủy");
        Fixture h;h.rider.worth=true;check(h.m->go({51,{4600,1000},0,"xa"}),"nhận đích");h.w.tick(*h.m);
        check(h.m->go({51,{1300,1000},0,"đích khác"}),"đích mới");h.rider.worth=false;h.rider.foot=g::Footing::ground;h.w.tick(*h.m);
        check(h.moves()==1,"đi tới đích mới");
    }
    {   // Không có Rider: đúng như trước.
        Fixture f;auto m=g::movement::make_mover(f.d);m->set_behavior_config(fixture::behavior("{}"));
        check(m->go({51,{4600,1000},0,"xa"})&&f.w.tick(*m)==c::TickResult::working&&f.moves()==1,"không có thú cưỡi");
    }
    std::cout<<"movement-mount=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"movement-mount=FAIL "<<e.what()<<"\n";return 1;}}
