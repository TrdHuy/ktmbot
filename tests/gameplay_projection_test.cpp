#include "../src/session/world_projection.hpp"
#include "../src/session/gameplay_catalog.hpp"
#include "../src/session/wire_helpers.hpp"
#include <stdexcept>
#include <iostream>

namespace k=ktmcore;
namespace ser=k::serialization;
static void check(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
int main(){
    try{
        const auto catalog=ktmbot::protocol::gameplay_reference_catalog();
        check(catalog->contains("role_data")&&catalog->contains("skill_data")&&catalog->contains("sprite_chat"),"catalog");
        ser::Object skill{{2,{std::int64_t{101}}},{3,{std::int64_t{1}}},{7,{true}}};
        ser::Object role{{1,{std::int64_t{77}}},{2,{std::string{"QA"}}},{5,{std::int64_t{1}}},
                         {12,{std::int64_t{6}}},{13,{std::int64_t{7800}}},{14,{std::int64_t{3400}}},
                         {16,{std::int64_t{90}}},{28,{ser::List{{skill}}}}};
        auto role_bytes=ser::encode_message(*catalog,"role_data",role);
        check(bool(role_bytes),"typed role encoding");
        auto initial=ser::decode_message(*catalog,"role_data",*role_bytes,{1,2,5,12,13,14});
        check(bool(initial),"typed role decode");
        k::session::Receiver receiver;
        receiver.context.active=true;
        receiver.inflate=ktmbot::protocol::inflate_bounded;
        const ktmbot::contracts::SessionIdentity identity{"bot1","qa",77,2,3};
        WorldProjection projection(std::move(*initial),receiver,catalog,identity,100);
        auto view=projection.view(identity);
        check(view.fresh_for(identity)&&view.server_state==&receiver.world,"single borrowed core world");
        auto wrong=identity;wrong.role_id=78;
        check(!projection.view(wrong).fresh_for(wrong),"role mismatch");
        wrong=identity; ++wrong.lease_epoch;
        check(!projection.view(wrong).fresh_for(wrong),"lease mismatch");
        wrong=identity; ++wrong.connection_generation;
        check(!projection.view(wrong).fresh_for(wrong),"connection generation mismatch");
        wrong=identity; wrong.world_id="other";
        check(!projection.view(wrong).fresh_for(wrong),"world mismatch");
        int marks=0,trials=0,chats=0,echoes=0,applies=0,others=0;
        projection.set_observer([&](const ser::Frame& f,const k::session::WorldEvent& e,std::uint64_t t){
            if(f.command==159){check(e.profile.row.has_value()&&t==200,"typed compressed chat event");++chats;}
            else if(f.command==150){check(!e.handled&&t==190&&std::string(f.body.begin(),f.body.end())=="77:501","raw pickup echo");++echoes;}
            else if(f.command==50083){check(!e.handled&&t==192,"trả lời đơn xin vào gia tộc");++applies;}
            else if(f.command==50155)++trials;
            else if(f.command==50050||f.command==50051)++marks;
            else ++others;
        });
        projection.observe({150,ktmbot::protocol::bytes("77:501")},1000,190);
        projection.observe({59999,ktmbot::protocol::bytes("77:501")},1000,191);
        projection.observe({50083,ktmbot::protocol::bytes("0")},1000,192);
        check(echoes==1&&applies==1&&others==0,"chỉ hai gói core không xử lý mà bot cần mới tới bộ não (KiemTheMobile#487)");
        auto chat=ser::encode_message(*catalog,"sprite_chat",{{1,{std::string{"QA"}}},
            {2,{std::string{"QA"}}},{3,{std::string{"test"}}},{4,{std::int64_t{1}}}});
        check(bool(chat),"chat encode");
        uLongf bound=compressBound(chat->size());ser::Bytes compressed(bound);
        check(compress2(compressed.data(),&bound,chat->data(),chat->size(),Z_BEST_SPEED)==Z_OK,"fixture compression");
        compressed.resize(bound);
        projection.observe({159,compressed},1000,200);
        check(chats==1&&projection.view(identity).observed_at_monotonic_ms==200,"core dispatched once");
        check(!ktmbot::protocol::inflate_bounded(compressed,1),"inflate cap");
        projection.observe({141,ktmbot::protocol::bytes("77:2:150:900")},1010,210);
        check(projection.snapshot().level==2,"real core state updates");
        auto transfer=ser::encode_message(*catalog,"scmap_change",{{1,{std::int64_t{77}}},
            {3,{std::int64_t{3}}},{4,{std::int64_t{1}}},{5,{std::int64_t{2}}},
            {6,{std::int64_t{3}}},{7,{std::int64_t{-1}}},{8,{std::int64_t{9}}}});
        check(bool(transfer),"transfer fixture");
        // Thiên Võ Đường (KiemTheMobile#517): 50155 là trạng thái đầy đủ, thẻ 12, 13 bỏ qua, next lạ coi như không có.
        const auto trial=[&](std::int64_t stage,std::int64_t next,const std::string& refusal,std::uint64_t when){
            const auto body=ser::encode_message(*ser::build_schema({{"d","int int int text text int int int int int int int int int text",{}}}),"d",
                {{1,{stage}},{2,{std::int64_t{9}}},{3,{std::int64_t{2}}},{4,{std::string{"Chặng"}}},{5,{std::string{"Mục tiêu"}}},{6,{std::int64_t{3}}},{7,{std::int64_t{8}}},
                 {8,{std::int64_t{341}}},{9,{std::int64_t{1500}}},{10,{std::int64_t{760}}},{11,{next}},{12,{std::int64_t{4}}},{13,{std::int64_t{5}}},{14,{std::int64_t{70}}},{15,{refusal}}});
            check(bool(body),"dojo fixture");
            projection.observe({50155,*body},1020,when);
        };
        check(!projection.view(identity).dojo&&!projection.view(identity).trying(),"chưa có 50155: không ở trong chuỗi");
        projection.observe({50155,{0xff,0xff}},1020,211);
        check(!projection.view(identity).dojo&&trials==0,"50155 hỏng: bỏ");
        trial(2,2,"bận",212);
        {
            const auto* d=projection.view(identity).dojo;
            check(d&&trials==1&&d->stage==2&&d->faction==9&&d->route==2&&d->title=="Chặng"&&d->goal=="Mục tiêu"&&d->done==3&&d->total==8&&d->map==341&&d->x==1500&&d->y==760&&
                  d->next==ktmbot::contracts::DojoNext::go&&d->fade==70&&d->refusal=="bận","50155 đủ trường");
            check(!projection.view(wrong).dojo,"khác phiên thì không thấy");
        }
        trial(3,9,"",213);
        check(trials==2&&projection.view(identity).dojo->stage==3&&projection.view(identity).dojo->next==ktmbot::contracts::DojoNext::none&&
              projection.view(identity).dojo->refusal.empty(),"gói mới thay hẳn gói cũ, next lạ là none");
        {
            const auto area=ser::decode_message(*catalog,"dynamic_area",*ser::encode_message(*ser::build_schema({{"d","int int int int text int int",{}}}),"d",
                {{1,{std::int64_t{5}}},{6,{std::int64_t{120}}},{7,{std::int64_t{1500}}}}),{1});
            check(area&&ktmcore::state::Entity(*area).number(6)==120&&ktmcore::state::Entity(*area).number(7)==1500,"50050: bán kính, hẹn nổ");
            const auto lent=ser::decode_message(*catalog,"skill_data",*ser::encode_message(*ser::build_schema({{"d","int int int long int int bool int int",{}}}),"d",
                {{2,{std::int64_t{21}}},{3,{std::int64_t{10}}},{9,{std::int64_t{8}}}}),{2,3});
            check(lent&&ktmcore::state::Entity(*lent).number(9)==8,"45000: số cấp đang mượn");
        }
        // Vệt của chuỗi không mang ResID (thẻ 4): core không giữ nhưng gói vẫn phải tới Hunter.
        projection.observe({50050,*ser::encode_message(*ser::build_schema({{"d","int int int - text int int",{}}}),"d",
            {{1,{std::int64_t{5}}},{2,{std::int64_t{1}}},{3,{std::int64_t{1}}},{6,{std::int64_t{120}}},{7,{std::int64_t{1500}}}})},1020,214);
        projection.observe({50051,ktmbot::protocol::bytes("5:6")},1020,215);
        check(marks==2,"50050, 50051 tới bộ não");
        projection.observe({123,*transfer},1020,220);
        receiver.context.active=false;   // core bỏ mọi gói tới giữa 123 và 106
        trial(4,0,"",221);
        check(trials==3&&projection.view(identity).dojo&&projection.view(identity).dojo->stage==4,"50155 giữa 123 và 106 vẫn nhận");
        receiver.context.active=true;
        check(!projection.view(identity).fresh_for(identity)&&projection.snapshot().map_resync_required,"map transfer invalidates view");
        check(!projection.acknowledge_region_play(identity,"77"),"cannot acknowledge before entering region");
        check(!projection.begin_region_entry(wrong,3),"wrong region transition authority");
        check(!projection.begin_region_entry(identity,6),"unexpected destination");
        check(projection.begin_region_entry(identity,3)&&!projection.begin_region_entry(identity,3),
              "consume transfer once for the same role and socket");
        const auto speed=[&](std::int64_t owner,std::int64_t n,std::uint64_t when){
            const auto sync=ser::encode_message(*catalog,"g2_c_move_speed_changed",{{1,{owner}},{2,{n}}});
            check(bool(sync),"speed fixture");
            projection.observe({45019,*sync},1020,when);
        };
        speed(77,20,230);
        check(!projection.view(identity).fresh_for(identity),"pre-PLAY speed cannot reopen stale state");
        check(!projection.acknowledge_region_play(wrong,"77")&&
              !projection.acknowledge_region_play(identity,"78"),"wrong PLAY authority/role");
        check(projection.acknowledge_region_play(identity,"77")&&
              !projection.acknowledge_region_play(identity,"77"),"consume correct PLAY once");
        speed(78,20,240); speed(77,0,250);
        check(!projection.view(identity).fresh_for(identity),"foreign or invalid speed cannot complete region entry");
        speed(77,20,260);
        check(projection.view(identity).fresh_for(identity)&&projection.view(identity).observed_at_monotonic_ms==260&&
              !projection.snapshot().map_resync_required&&projection.snapshot().map==3&&
              projection.snapshot().x==1&&projection.snapshot().y==2,
              "same socket region sync restores fresh destination without guessing position");
        std::cout<<"gameplay-projection=PASS (typed core fixture; source reference catalog, no live QA)\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"gameplay-projection=FAIL "<<e.what()<<"\n";return 1;}
}
