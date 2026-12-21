#include "../../src/worker/attribute_session.hpp"
#include "../../src/worker/faction_session.hpp"
#include "../../src/worker/skill_session.hpp"
#include "../../src/protocol/gameplay_catalog.hpp"
#include <cstdlib>
#include <iostream>
namespace w=ktmbot::worker;
namespace c=ktmbot::contracts;
namespace k=ktmcore;
static void require(bool yes,const char* why){if(!yes){std::cerr<<"FAIL "<<why<<'\n';std::exit(1);}}
static void attribute_session(){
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
    auto finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity& id,const std::string&,bool reconciled){
        if(o.phase==c::RequestPhase::indeterminate){++ambiguous;return !reconciled;}
        require(reconciled&&id.connection_generation==2&&o.request.session.connection_generation==1,"no forged authority");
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
    report(6,51,105);require(tick(106)&&ambiguous==1&&resolved==0,"require fresh persistence proof");
    session.bind();++view.session.connection_generation;gate.session=view.session;
    require(!tick(110)&&queries==2&&allocations==1,"read-only query after reload, no replay");
    report(6,51,111);require(!tick(112)&&session.done()&&resolved==1,"fresh attributes confirm old intent");
    require(!tick(200)&&allocations==1&&resolved==1,"terminal state stable");
    std::cout<<"b3-attribute-session=PASS (synthetic unit)\n";
}


using I=std::int64_t;
using Obj=k::serialization::Object;
// Bộ giả lập chung cho FactionSession/SkillSession: một World tổng hợp có hình dạng như gói server,
// không phải GameServer thật.
struct Rig {
    k::session::World world;std::shared_ptr<const k::serialization::Schema> catalog=ktmbot::protocol::gameplay_reference_catalog();
    const k::serialization::Schema& schema=*catalog;c::CoreStateView view;c::WorkerBudget gate;
    int sends=0,reservations=0,ambiguous=0,resolved=0,rejected=0;int last_cmd=0;
    Rig():view{{"bot","qa",123,1,1},&world,100,false},gate{view.session,1,0,4096,1,true,true,true}{}
    void reload_identity(){++view.session.connection_generation;gate.session=view.session;}
    w::QaStartIntent start(){return [this](const c::ProtocolRequest& r,const std::string&){++reservations;return r.has_side_effect&&r.session.role_id==123;};}
    w::QaFinishIntent finish(){
        return [this](const c::ProtocolOutcome& o,const c::SessionIdentity& id,const std::string&,bool reconciled){
            if(o.phase==c::RequestPhase::indeterminate){++ambiguous;return !reconciled;}
            if(o.phase==c::RequestPhase::rejected){require(reconciled,"rejection only after proof");++rejected;return true;}
            require(reconciled&&id.connection_generation>o.request.session.connection_generation,"no forged authority");
            require(o.phase==c::RequestPhase::confirmed&&o.postcondition_verified,"verified outcome");++resolved;return true;};
    }
    k::session::Send send(){return [this](int cmd,std::span<const std::uint8_t>){last_cmd=cmd;++sends;return true;};}
};
static c::SessionIdentity other_role(const c::SessionIdentity& id){auto o=id;o.role_id=124;return o;}

// ---------- FactionSession ----------
static ktmbot::gameplay::build::Catalog faction_catalog(int gender){
    return {"sha-config",{{1,{1,gender,1,{{1,true,{21,22}},{2,true,{29}}}}}}};
}
static void faction_role(Rig& r,int faction,int sex=0,int level=12){
    r.world.bind({{1,{I{123}}},{3,{I{sex}}},{4,{I{faction}}},{5,{I{level}}},{9,{I{100}}},{45,{I{0}}}});
}
static void open_dialog(Rig& r,w::FactionSession& s,I conversation,int template_id,std::set<I> choices,std::uint64_t at,
                        const c::SessionIdentity* who=nullptr){
    r.world.dialog.open({{conversation,9001},choices,{},false,{}});
    s.observe_dialog({who?*who:r.view.session,conversation,9001,template_id,choices,false,0,at});
}
static ktmbot::gameplay::build::ProgressionPolicy faction_policy(int attempts=1){
    auto p=ktmbot::gameplay::build::ProgressionPolicy::parse("faction=1\nbranch=1\nnpc=3512\nchoice=1\nwait_ms=2000\nattempts="+std::to_string(attempts)+"\n");
    return p;
}
static void faction_success_and_gates(){
    auto policy=faction_policy();auto catalog=faction_catalog(-1);
    Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
    auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
    require(!tick(100)&&r.sends==0,"no dialog, nothing sent");
    open_dialog(r,s,777,3512,{1,2},90,&r.view.session);
    // Hội thoại của phiên khác, sai NPC, hoặc không có lựa chọn phải không bao giờ gây gửi gói.
    auto stale=r.view.session;stale.connection_generation=9;
    open_dialog(r,s,777,3512,{1,2},90,&stale);require(!tick(101)&&r.sends==0,"dialog of another session ignored");
    open_dialog(r,s,777,9999,{1,2},90);require(!tick(102)&&r.sends==0,"dialog of another NPC ignored");
    open_dialog(r,s,777,3512,{2},90);require(!tick(103)&&r.sends==0,"choice not offered ignored");
    open_dialog(r,s,777,3512,{1,2},150);require(!tick(104)&&r.sends==0,"dialog newer than observed state ignored");
    open_dialog(r,s,777,3512,{1,2},90);
    require(!tick(105)&&r.sends==1&&r.last_cmd==50006&&r.reservations==1,"exactly one 50006 after server dialog");
    require(!tick(106)&&r.sends==1,"no resend while waiting");
    // Gói 50003 của người khác không xác nhận dù role của mình vừa đổi.
    r.world.bind({{1,{I{123}}},{3,{I{0}}},{4,{I{1}}},{5,{I{12}}},{9,{I{100}}},{45,{I{0}}}});
    k::session::WorldEvent ev;s.observe(50003,ev,other_role(r.view.session),107);
    require(!tick(108)&&r.resolved==0&&r.ambiguous==0,"other role's 50003 never confirms");
    s.observe(50003,ev,r.view.session,109);
    require(tick(110)&&r.ambiguous==1&&r.resolved==0,"own 50003 requires fresh role proof");
    s.bind();r.reload_identity();
    // Đăng nhập lại nhưng role khác người: không được chấp nhận.
    auto foreign=r.view.session;foreign.role_id=124;auto good=r.view.session;
    r.view.session=foreign;r.gate.session=foreign;
    require(!tick(120)&&!s.done(),"reload as another role cannot prove persistence");
    r.view.session=good;r.gate.session=good;
    require(!tick(121)&&s.done()&&r.resolved==1&&r.sends==1,"reloaded faction confirms old intent without resend");
    require(!tick(200)&&r.sends==1&&r.resolved==1,"terminal state stable");
}
static void faction_ack_lost_and_disconnect(){
    auto policy=faction_policy();auto catalog=faction_catalog(-1);
    {   // mất ACK/50003: role nạp lại vẫn có phái -> thành công, không gửi lại
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);require(!tick(100)&&r.sends==1,"sent");
        faction_role(r,1);require(!tick(150)&&r.ambiguous==0,"within deadline without 50003 stays pending");
        require(tick(200)&&r.ambiguous==1,"lost 50003: deadline marks uncertain");
        s.bind();r.reload_identity();require(!tick(210)&&s.done()&&r.sends==1&&r.resolved==1,"applied after reload, no replay");
    }
    {   // mất kết nối giữa chừng sau khi gửi
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);require(!tick(100)&&r.sends==1,"sent");
        s.interrupted(fin,101,2000);require(r.ambiguous==1,"disconnect journals uncertainty");
        require(!tick(102)&&r.sends==1,"no replay before reconnect");
        faction_role(r,1);s.bind();r.reload_identity();
        require(!tick(110)&&s.done()&&r.sends==1&&r.resolved==1,"reload proves disconnected join");
    }
    {   // mất kết nối trước khi gửi: bắt đầu lại, không có intent treo
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);s.interrupted(fin,95,2000);
        require(!tick(100)&&r.sends==0&&r.ambiguous==0,"disconnect before send forgets stale dialog");
        r.reload_identity();open_dialog(r,s,2,3512,{1},95);
        require(!tick(110)&&r.sends==1,"fresh dialog after reconnect is used once");
    }
    {   // không bao giờ reconnect: hết thời gian chờ thì thất bại có kiểm soát
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);tick(100);s.interrupted(fin,101,2000);
        require(!tick(2200)&&s.failed()&&r.sends==1,"reconnect timeout fails without replay");
    }
}
static void faction_rejected_and_bounds(){
    auto catalog=faction_catalog(-1);
    {   // server từ chối (không đổi phái): thất bại, đã chứng minh bằng role nạp lại
        auto policy=faction_policy(1);
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);tick(100);require(r.sends==1,"sent");
        require(tick(200)&&r.ambiguous==1,"no 50003 by deadline");
        s.bind();r.reload_identity();tick(210);
        require(s.failed()&&r.rejected==1&&r.resolved==0&&r.sends==1,"rejection proven, no second send when attempts=1");
    }
    {   // attempts=2: chỉ thử lại sau khi đã chứng minh chưa áp dụng, rồi dừng
        auto policy=faction_policy(2);
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);tick(100);tick(200);
        s.bind();r.reload_identity();tick(210);
        require(!s.failed()&&!s.done()&&r.sends==1&&r.rejected==1,"retry allowed after proven rejection");
        tick(211);require(r.sends==1,"retry waits for a fresh server dialog");
        open_dialog(r,s,2,3512,{1},200);tick(220);require(r.sends==2&&s.attempts_used()==2,"second attempt sent once");
        tick(330);s.bind();r.reload_identity();tick(340);
        require(s.failed()&&r.rejected==2&&r.sends==2&&r.resolved==0,"attempt limit stops resending");
    }
    {   // role nạp lại mang phái khác: không phải thành công và không thử lại
        auto policy=faction_policy(2);
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        auto tick=[&](std::uint64_t now){r.view.observed_at_monotonic_ms=now;return s.tick(policy,catalog,r.view,r.gate,r.schema,now,100,st,fin,snd);};
        open_dialog(r,s,1,3512,{1},90);tick(100);tick(200);faction_role(r,2);
        s.bind();r.reload_identity();tick(210);
        require(s.failed()&&r.sends==1&&r.resolved==0,"other faction after reload is a failure");
    }
    {   // đã thuộc phái đúng: không gửi gì; sai phái: chặn; sai giới tính theo Faction.xml: chặn
        auto policy=faction_policy(1);
        Rig a;faction_role(a,1);w::FactionSession sa;auto sta=a.start();auto fa=a.finish();auto sda=a.send();
        a.view.observed_at_monotonic_ms=100;sa.tick(policy,catalog,a.view,a.gate,a.schema,100,100,sta,fa,sda);
        require(sa.done()&&sa.already_member()&&a.sends==0&&a.reservations==0,"already member needs no write");
        Rig b;faction_role(b,3);w::FactionSession sb;auto stb=b.start();auto fb=b.finish();auto sdb=b.send();
        open_dialog(b,sb,1,3512,{1},90);b.view.observed_at_monotonic_ms=100;
        sb.tick(policy,catalog,b.view,b.gate,b.schema,100,100,stb,fb,sdb);
        require(sb.failed()&&b.sends==0,"other faction is not re-joined");
        auto male_only=faction_catalog(0);
        Rig c;faction_role(c,0,1);w::FactionSession sc;auto stc=c.start();auto fc=c.finish();auto sdc=c.send();
        open_dialog(c,sc,1,3512,{1},90);c.view.observed_at_monotonic_ms=100;
        sc.tick(policy,male_only,c.view,c.gate,c.schema,100,100,stc,fc,sdc);
        require(sc.failed()&&c.sends==0,"gender gate from Faction.xml blocks send");
        Rig d;faction_role(d,0,0,9);w::FactionSession sd;auto std_=d.start();auto fd=d.finish();auto sdd=d.send();
        auto strict=faction_policy(1);strict.min_level=10;open_dialog(d,sd,1,3512,{1},90);d.view.observed_at_monotonic_ms=100;
        sd.tick(strict,catalog,d.view,d.gate,d.schema,100,100,std_,fd,sdd);
        require(sd.failed()&&d.sends==0,"level gate from policy blocks send");
    }
    {   // hội thoại không bao giờ mở: hết thời gian thì dừng, không gửi
        auto policy=faction_policy(1);
        Rig r;faction_role(r,0);w::FactionSession s;auto st=r.start();auto fin=r.finish();auto snd=r.send();
        r.view.observed_at_monotonic_ms=100;s.tick(policy,catalog,r.view,r.gate,r.schema,100,100,st,fin,snd);
        r.view.observed_at_monotonic_ms=2200;s.tick(policy,catalog,r.view,r.gate,r.schema,2200,100,st,fin,snd);
        require(s.failed()&&r.sends==0,"missing dialog times out without sending");
    }
}

// ---------- SkillSession ----------
static w::SkillConfig skill_config(){
    w::SkillConfig c;c.catalog={"sha-config",{{2,{2,-1,1,{{7,true,{101,102}}}}}}};
    for(int id:{101,102}){k::gameplay::Skill d;d.id=id;d.faction=2;d.route=7;d.requirement=1;d.maximum=5;d.name="s";c.book.skills[id]=d;}
    return c;
}
static void skill_role(Rig& r,int route,int points,int l101,int l102,int level=12,int faction=2){
    auto row=[](int id,int level){return k::serialization::Value{Obj{{2,{I{id}}},{3,{I{level}}},{6,{I{0}}},{7,{true}}}};};
    k::serialization::List list{row(101,l101),row(102,l102)};
    r.world.bind({{1,{I{123}}},{3,{I{0}}},{4,{I{faction}}},{5,{I{level}}},{9,{I{100}}},{45,{I{route}}},{28,{list}},{49,{I{points}}}});
}
static ktmbot::gameplay::build::ProgressionPolicy skill_policy(int attempts=1){
    return ktmbot::gameplay::build::ProgressionPolicy::parse("faction=2\nbranch=7\nwait_ms=2000\nattempts="+std::to_string(attempts)+"\nskill=101:2\nskill=102:1\n");
}
static void skill_session_cases(){
    auto cfg=skill_config();k::session::WorldEvent ev;
    auto mk=[&](auto& r,auto& s,const ktmbot::gameplay::build::ProgressionPolicy& policy){
        return [&,policy](std::uint64_t now){
            r.view.observed_at_monotonic_ms=now;
            auto st=r.start();auto fin=r.finish();auto snd=r.send();
            return s.tick(policy,cfg,r.view,r.gate,r.schema,now,100,st,fin,snd);};
    };
    {   // thành công: route 0 -> 7, 3 điểm -> 0, một gói 45001, rồi 45000 mới và đăng nhập lại
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy();auto tick=mk(r,s,policy);
        require(!tick(100)&&r.sends==0,"no 45000 observed yet");
        s.observe(45000,ev,r.view.session,101);
        require(!tick(102)&&r.sends==1&&r.last_cmd==45001&&r.reservations==1,"one 45001 from server skill list");
        require(!tick(103)&&r.sends==1,"no resend while waiting");
        skill_role(r,7,0,2,1);s.observe(45000,ev,r.view.session,104);
        require(tick(105)&&r.ambiguous==1&&r.resolved==0,"live 45000 still needs reload proof");
        s.bind();r.reload_identity();skill_role(r,7,0,2,1);s.observe(45000,ev,r.view.session,110);
        require(!tick(111)&&s.done()&&r.resolved==1&&r.sends==1,"persisted skill list confirms old intent");
        require(!tick(200)&&r.sends==1,"terminal state stable");
    }
    {   // mất 45000 (ACK): vẫn đăng nhập lại để kiểm tra, không gửi lại
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy();auto tick=mk(r,s,policy);
        s.observe(45000,ev,r.view.session,101);tick(102);require(r.sends==1,"sent");
        skill_role(r,7,0,2,1);require(!tick(150)&&r.ambiguous==0,"no live 45000 -> wait");
        require(tick(210)&&r.ambiguous==1,"deadline -> uncertain");
        s.bind();r.reload_identity();s.observe(45000,ev,r.view.session,220);
        require(!tick(221)&&s.done()&&r.sends==1,"reload proves lost ACK");
    }
    {   // server từ chối = đóng kết nối; đăng nhập lại vẫn y nguyên -> thất bại có chứng cứ (attempts=1)
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy(1);auto tick=mk(r,s,policy);
        s.observe(45000,ev,r.view.session,101);tick(102);
        auto fin=r.finish();s.interrupted(fin,103,2000);require(r.ambiguous==1,"socket close is uncertain, not success");
        s.bind();r.reload_identity();s.observe(45000,ev,r.view.session,110);tick(111);
        require(s.failed()&&r.rejected==1&&r.resolved==0&&r.sends==1,"rejection proven by unchanged reload");
    }
    {   // attempts=2: thử lại đúng một lần rồi dừng
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy(2);auto tick=mk(r,s,policy);
        s.observe(45000,ev,r.view.session,101);tick(102);auto fin=r.finish();s.interrupted(fin,103,2000);
        s.bind();r.reload_identity();s.observe(45000,ev,r.view.session,110);tick(111);
        require(!s.failed()&&r.rejected==1&&r.sends==1,"retry after proof");
        tick(112);require(r.sends==2&&s.attempts_used()==2,"second send after proven rejection");
        s.interrupted(fin,113,2000);s.bind();r.reload_identity();s.observe(45000,ev,r.view.session,120);tick(121);
        require(s.failed()&&r.sends==2&&r.rejected==2,"attempt limit reached");
    }
    {   // trạng thái lạ sau khi đăng nhập lại (không phải cũ cũng không phải đích): thất bại
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy(2);auto tick=mk(r,s,policy);
        s.observe(45000,ev,r.view.session,101);tick(102);auto fin=r.finish();s.interrupted(fin,103,2000);
        skill_role(r,7,2,1,0);s.bind();r.reload_identity();s.observe(45000,ev,r.view.session,110);tick(111);
        require(s.failed()&&r.sends==1&&r.resolved==0,"partial state is not success and not retried");
    }
    {   // sai người/sai phiên: 45000 của role khác hoặc thế hệ cũ không được dùng
        Rig r;skill_role(r,0,3,0,0);w::SkillSession s;auto policy=skill_policy();auto tick=mk(r,s,policy);
        s.observe(45000,ev,other_role(r.view.session),101);
        require(!tick(102)&&r.sends==0,"another role's 45000 cannot trigger a write");
        auto old=r.view.session;++old.connection_generation;s.observe(45000,ev,old,103);
        require(!tick(104)&&r.sends==0,"other generation's 45000 ignored");
        s.observe(45000,ev,r.view.session,105);tick(106);require(r.sends==1,"own 45000 enables one write");
        skill_role(r,7,0,2,1);s.observe(45000,ev,other_role(r.view.session),107);
        require(!tick(108)&&r.ambiguous==0&&r.resolved==0,"foreign 45000 never confirms");
        require(tick(210)&&r.ambiguous==1,"deadline marks uncertain");
        s.bind();r.reload_identity();auto foreign=r.view.session;foreign.role_id=124;
        r.view.session=foreign;r.gate.session=foreign;
        require(!tick(300)&&!s.done()&&r.resolved==0&&r.sends==1,"another role cannot reconcile");
    }
    {   // đã đủ cấp: không ghi; không có điểm: không ghi; phái sai: chặn
        Rig a;skill_role(a,7,0,2,1);w::SkillSession sa;auto pa=skill_policy();auto ta=mk(a,sa,pa);
        sa.observe(45000,ev,a.view.session,101);ta(102);
        require(sa.done()&&sa.already_satisfied()&&a.sends==0&&a.reservations==0,"already satisfied needs no write");
        Rig b;skill_role(b,0,0,0,0);w::SkillSession sb;auto pb=skill_policy();auto tb=mk(b,sb,pb);
        sb.observe(45000,ev,b.view.session,101);tb(102);require(sb.failed()&&b.sends==0,"no unspent points -> no invented allocation");
        Rig c;skill_role(c,0,3,0,0,12,5);w::SkillSession sc;auto pc=skill_policy();auto tc=mk(c,sc,pc);
        sc.observe(45000,ev,c.view.session,101);tc(102);require(sc.failed()&&c.sends==0,"wrong faction blocks allocation");
        Rig d;skill_role(d,3,3,0,0);w::SkillSession sd;auto pd=skill_policy();auto td=mk(d,sd,pd);
        sd.observe(45000,ev,d.view.session,101);td(102);require(sd.failed()&&d.sends==0,"different existing branch is not respecced");
        Rig e;skill_role(e,0,3,0,0);w::SkillSession se;auto pe=skill_policy();auto te=mk(e,se,pe);
        te(100);te(2200);require(se.failed()&&e.sends==0,"skill list never arrives -> bounded wait");
    }
}
static void skill_book_loader(){
    const char* xml=R"(<SkillData><Skill ID="21" Name="Phục Ma" FactionID="1" SubID="1" RequireLevel="10" MaxSkillLevel="20" IsCanAddPoint="true"/>
<Skill ID="22" Name="Bị động" FactionID="1" SubID="1" RequireLevel="1" MaxSkillLevel="0" IsCanAddPoint="true"/>
<Skill ID="23" Name="Không cộng" FactionID="1" SubID="1" RequireLevel="1" MaxSkillLevel="5" IsCanAddPoint="false"/></SkillData>)";
    std::string error;auto book=w::load_skill_book(xml,error);
    require(book&&book->skills.size()==1&&book->skill(21)&&book->skill(21)->requirement==10&&book->skill(21)->maximum==20&&
            book->skill(21)->faction==1&&book->skill(21)->route==1,"only point-addable skills reach the planner");
    require(!w::load_skill_book("<SkillData><Skill ID=\"1\"/></SkillData>",error)&&error=="invalid_skill_xml","incomplete skill row rejected");
    if(const char* dir=std::getenv("KTMBOT_B3_CONFIG_DIR")){
        // Kiểm tra tùy chọn trên cấu hình thật của bundle QA (chỉ đọc).
        auto slurp=[&](const char* rel){std::ifstream in(std::string(dir)+"/"+rel,std::ios::binary);return std::string(std::istreambuf_iterator<char>(in),{});};
        auto real=w::load_skill_book(slurp("KT_Skill/SkillData.xml"),error);
        auto fact=ktmbot::gameplay::build::load_faction_catalog(slurp("KT_Faction/Faction.xml"),"real",error);
        require(real&&fact&&fact->factions.size()==13&&real->skill(21)&&real->skill(21)->requirement==10,"real bundle config loads");
        // Lập kế hoạch thật trên cấu hình thật: cấp 12, 5 điểm, Thiếu Lâm nhánh 1, ưu tiên kỹ năng 21 lên cấp 2.
        w::SkillConfig cfg;cfg.catalog=*fact;cfg.book=*real;
        k::serialization::List rows;
        for(int id:fact->find(1)->branches[0].skill_ids)rows.push_back(k::serialization::Value{Obj{{2,{I{id}}},{3,{I{0}}},{6,{I{0}}},{7,{true}}}});
        k::session::World world;world.bind({{1,{I{123}}},{3,{I{0}}},{4,{I{1}}},{5,{I{12}}},{9,{I{100}}},{45,{I{0}}},{28,{rows}},{49,{I{5}}}});
        c::CoreStateView view{{"bot","qa",123,1,1},&world,100,false};
        auto snap=w::ap::from_core(view,0,90);
        auto policy=ktmbot::gameplay::build::ProgressionPolicy::parse("faction=1\nbranch=1\nskill=21:2\n");
        auto plan=ktmbot::gameplay::skills::plan_with_core(snap,cfg.catalog,policy.preference,cfg.core_faction(1),cfg.book,1);
        require(plan&&plan->branch==1&&plan->points_after==3&&plan->additions.size()==1&&plan->additions[0]==std::pair<int,int>{21,2},
                "real config plans skill 21 to level 2 within server-bounded points");
        std::cout<<"b3-real-config=OK skills="<<real->skills.size()<<" factions="<<fact->factions.size()<<"\n";
    }
}
int main(){
    attribute_session();
    faction_success_and_gates();faction_ack_lost_and_disconnect();faction_rejected_and_bounds();
    skill_session_cases();skill_book_loader();
    std::cout<<"b3-faction-skill-session=PASS (synthetic unit)\n";
}
