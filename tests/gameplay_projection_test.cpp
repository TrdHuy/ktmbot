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
        int chats=0,echoes=0,applies=0,others=0;
        projection.set_observer([&](const ser::Frame& f,const k::session::WorldEvent& e,std::uint64_t t){
            if(f.command==159){check(e.profile.row.has_value()&&t==200,"typed compressed chat event");++chats;}
            else if(f.command==150){check(!e.handled&&t==190&&std::string(f.body.begin(),f.body.end())=="77:501","raw pickup echo");++echoes;}
            else if(f.command==50083){check(!e.handled&&t==192,"trả lời đơn xin vào gia tộc");++applies;}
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
        projection.observe({123,*transfer},1020,220);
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
