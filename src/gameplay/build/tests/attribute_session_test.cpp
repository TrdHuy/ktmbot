#include "../attribute_session.hpp"
#include <cstdlib>
#include <iostream>
namespace w=ktmbot::worker;
namespace c=ktmbot::contracts;
namespace k=ktmcore;
static void require(bool yes,const char* why){if(!yes){std::cerr<<"FAIL "<<why<<'\n';std::exit(1);}}
int main(){
    k::session::World world;world.bind({{1,{std::int64_t{123}}},{5,{std::int64_t{2}}}});
    k::serialization::Schema schema;k::session::install_world_layouts(schema);
    c::CoreStateView view{{"bot","qa",123,1,1},&world,100,false};
    c::WorkerBudget gate{view.session,1,0,4096,1,true,true,true};
    w::AttributePolicy policy;policy.cap=4;policy.preference.attribute_weights={1,1,1,1};
    w::AttributeSession session;int queries=0,allocations=0,reservations=0,resolved=0,ambiguous=0;
    auto send=[&](int cmd,std::span<const std::uint8_t> body){
        if(cmd==50001)++queries;
        else if(cmd==516){++allocations;auto row=k::serialization::decode_fields(body);require(row&&w::ap::detail::number(*row,1)==123,"core role ID");
            for(int i=2;i<=5;++i)require(w::ap::detail::number(*row,i)==1,"bounded weighted allocation");}
        else require(false,"unexpected command");return true;};
    auto start=[&](const c::ProtocolRequest& r,const std::string&){++reservations;return r.has_side_effect&&r.session.role_id==123;};
    // Contract luôn ở trong game: mọi xác nhận ở cùng phiên (thế hệ 1), không bao giờ là đối chiếu của phiên mới.
    auto finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity& id,const std::string&,bool reconciled){
        if(o.phase==c::RequestPhase::indeterminate){++ambiguous;return !reconciled;}
        require(!reconciled&&id.connection_generation==1&&o.request.session.connection_generation==1,"same-session authority");
        require(o.phase==c::RequestPhase::confirmed&&o.postcondition_verified,"verified outcome");++resolved;return true;};
    auto tick=[&](std::uint64_t now){view.observed_at_monotonic_ms=now;return session.tick(policy,view,gate,schema,now,100,start,finish,send);};
    auto report=[&](std::int64_t remain,std::int64_t stats,std::uint64_t now){
        k::session::WorldEvent ev;using k::serialization::Object;
        Object attrs{{1,{remain}},{13,{stats}},{14,{stats}},{15,{stats}},{16,{stats}}};
        ev.profile.row=Object{{1,{attrs}},{2,{true}}};session.observe(50001,ev,view.session,now);
    };
    require(!tick(100)&&queries==1&&allocations==0,"query before spending");
    report(10,50,101);require(!tick(102)&&allocations==1&&reservations==1,"send exactly once after report");
    k::session::WorldEvent ack;ack.profile.allocated=true;session.observe(516,ack,view.session,103);
    require(!tick(104)&&resolved==0,"ACK alone insufficient");
    report(6,51,105);require(!tick(106)&&resolved==0&&ambiguous==0,"live report: verify by a second profile query");
    require(!tick(107)&&queries==2&&allocations==1,"second read-only 50001 on the same session, no replay");
    require(!tick(108)&&!session.done(),"stale report before the query is not proof");
    report(6,51,109);require(!tick(110)&&session.done()&&resolved==1&&ambiguous==0,"fresh profile confirms in session");
    require(!tick(200)&&allocations==1&&resolved==1&&queries==2,"terminal state stable");
    std::cout<<"b3-attribute-session=PASS (synthetic unit)\n";
}
