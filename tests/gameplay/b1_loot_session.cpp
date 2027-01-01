#include "../../src/gameplay/loot/session.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include <iostream>
#include <stdexcept>
namespace c=ktmbot::contracts;
namespace w=ktmbot::gameplay::loot;
namespace l=ktmbot::gameplay::loot;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Object bag_row(I db=5001,I item=501,I count=4,I index=3,I binding=0){
    return {{1,{db}},{2,{item}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{count}},{10,{binding}},{11,{index}}};
}
struct Fixture {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    c::SessionIdentity id{"bot;loot","world;qa",17,2,3};
    w::LootSession loot;
    l::LootPolicy policy;
    std::uint64_t sequence=0;
    std::vector<c::ProtocolRequest> admissions;
    std::vector<c::ProtocolOutcome> outcomes;
    std::vector<std::string> before,receipts,sent;
    bool admit=true,send_ok=true,finish_ok=true,owns=true,resync=false;
    Fixture(bool existing=false){
        auto p=l::LootPolicy::parse("limit 600 3000 700 4\nfilter 0 0 1 -1 1\nitem 501 0 10 "+std::string(64,'a')+"\nmap 35 501\n");
        check(bool(p),"fixture explicit loot policy");policy=*p;
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{25,{I(100)}}});
        receiver.context.active=true;receiver.world.items.insert(501);receiver.world.items.insert(502);
        if(existing)check(receiver.world.goods.storage.replace(0,{bag_row()}),"preexisting instance");
    }
    c::CoreStateView view(std::uint64_t now=1000)const{return {id,&receiver.world,now,resync};}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& outcome,const c::SessionIdentity& authority,const std::string& text,bool reconciled){
        check(!reconciled,"normal pickup never claims reconnect reconciliation");
        check(c::same_authority(authority,outcome.request.session),"journal retains original full authority");
        if(outcome.phase==c::RequestPhase::confirmed&&!finish_ok)return false;
        outcomes.push_back(outcome);receipts.push_back(text);return true;
    };}
    w::LootSession::Tick tick(std::uint64_t now=1000,bool available=true){
        return loot.tick(policy,view(now),{id,1,0,4096,1,owns,true,true},receiver,*schema,now,sequence,
            [&](const c::ProtocolRequest& request,const std::string& text){
                check(sent.size()==admissions.size(),"each prior send has exactly one admission");
                if(!admit)return false;admissions.push_back(request);before.push_back(text);return true;},finish(),
            [&](int command,std::span<const std::uint8_t> body){
                check(command==150,"only core-generated ordinary pickup request");
                check(admissions.size()==sent.size()+1,"durable callback completed before send");
                sent.emplace_back(body.begin(),body.end());return send_ok;},available);
    }
    void receive(int command,s::Bytes bytes,std::uint64_t now=1100){
        auto event=receiver.world.receive({command,bytes},*schema,true);
        loot.observe(command,event,receiver.world,id,now,bytes);
    }
    void text(int command,const std::string& text,std::uint64_t now=1100){receive(command,{text.begin(),text.end()},now);}
    void pack(I owner=17,I count=1,I item=501,I x=110,I auto_id=301,I forge=0){
        auto raw=s::encode_message(*schema,"new_goods_pack_data",{{1,{owner}},{2,{auto_id}},{3,{x}},{4,{I(100)}},
            {5,{item}},{6,{I(12345)}},{7,{I(-1)}},{9,{count}},{10,{I(0)}},{11,{forge}}});
        check(bool(raw),"actual147 source schema");receive(147,*raw,900);
    }
    void add(I item=501,I count=1,I db=6001,I actor=17,I binding=0,I index=4,I forge=0,std::uint64_t now=1100){
        auto raw=s::encode_message(*schema,"add_goods_data",{{1,{actor}},{2,{db}},{3,{item}},{4,{forge}},{5,{count}},
            {6,{binding}},{7,{I(0)}},{8,{I(1)}},{9,{std::string("1900-01-01 12$00$00")}},{10,{I(100)}},
            {11,{index}},{12,{s::Object{}}},{13,{I(-1)}},{14,{std::string{}}},{15,{I(0)}}});
        check(bool(raw),"actual130 source schema");receive(130,*raw,now);
    }
    void change(int count=5,int db=5001,int index=3,int notify=1,std::uint64_t now=1100){
        receive(131,s::encode_direct(std::array<std::int32_t,8>{0,3,db,-1,0,count,index,notify}),now);
    }
    void complete(bool stack=false,std::uint64_t now=1100){
        if(stack)change(5,5001,3,1,now);else add(501,1,6001,17,0,4,0,now);
        text(148,"301:17",now+1);text(150,"17:501",now+2);tick(now+3);
    }
    unsigned confirmed()const{unsigned n=0;for(const auto& row:outcomes)n+=row.phase==c::RequestPhase::confirmed;return n;}
    unsigned indeterminate()const{unsigned n=0;for(const auto& row:outcomes)n+=row.phase==c::RequestPhase::indeterminate;return n;}
};
int main(){
    {
        Fixture f;f.pack();check(f.receiver.world.population.packs.live.empty(),"raw147 initially pending");
        check(f.tick().handled&&f.loot.active(),"host advances and admits own pack");
        check(f.sent==std::vector<std::string>{"17:301:501"},"official core C150 exact payload");
        check(f.before.front().find("count=1;drop-owner=17")!=std::string::npos,"durable source pack baseline");
        f.add();f.tick(1101);check(!f.confirmed(),"positive bag delta alone is not pickup");
        f.text(148,"301:17",1102);f.tick(1103);check(!f.confirmed(),"bag plus own removal still needs echo");
        f.text(150,"17:501",1104);f.tick(1105);
        check(f.confirmed()==1&&!f.loot.active()&&!f.loot.failed(),"all three real receipts commit once");
        check(f.receipts.back().find("db-count-before=0;db-count-after=1")!=std::string::npos,"new instance quantity evidence");
        check(f.receipts.back().find("bot-hex=626f743b6c6f6f74")!=std::string::npos,"authority strings encoded unambiguously");
        f.tick(1800);check(f.sent.size()==1,"confirmed pack never replayed");
    }
    {
        Fixture f(true);f.pack();f.tick();f.complete(true);
        check(f.confirmed()==1&&f.receipts.back().find("db-count-before=4;db-count-after=5")!=std::string::npos,"existing exact stack increment supported");
    }
    // Gói nhiều cái: trùm Vượt ải gia tộc rơi 50 Đồng Tiền Cổ một gói (175, 01/01/2027 16:10: bot bỏ qua cả 10 gói).
    {
        Fixture f;f.policy.items.at(501).max_stack=100;f.pack(17,50);f.tick();
        check(f.sent.size()==1&&f.before.front().find(";count=50;")!=std::string::npos,"a pack of fifty is requested");
        f.add(501,50);f.text(148,"301:17",1101);f.text(150,"17:501",1102);f.tick(1103);
        check(f.confirmed()==1&&f.receipts.back().find("item-count-after=50;")!=std::string::npos,"fifty new pieces confirmed");
    }
    {   // Lấp đầy chồng cũ rồi thêm chồng mới, thiếu một nửa thì chưa xong.
        Fixture f(true);f.pack(17,10);f.tick();
        f.change(10);f.text(148,"301:17",1101);f.text(150,"17:501",1102);f.tick(1103);
        check(f.confirmed()==0&&f.loot.active(),"half of a split pack is not the pickup");
        f.add(501,4,6001,17,0,4,0,1104);f.tick(1105);
        check(f.confirmed()==1&&f.receipts.back().find("item-count-before=4;")!=std::string::npos&&
              f.receipts.back().find("item-count-after=14;")!=std::string::npos,"split pack confirmed across two stacks");
    }
    {   // Nhiều hơn số trong gói là mâu thuẫn.
        Fixture f;f.pack(17,3);f.tick();f.add(501,4);f.tick(1200);
        check(f.loot.failed()&&!f.confirmed(),"more than the pack held is a conflict");
    }
    {   // Trùm rơi cả đống: món của mình đứng cuối hàng đợi vẫn được xét ngay nhịp đầu.
        Fixture f;for(I i=0;i<60;++i)f.pack(99,1,501,110,400+i);
        f.pack();f.tick();
        check(f.sent==std::vector<std::string>{"17:301:501"},"own pack behind sixty foreign packs is seen at once");
    }
    for(int which=0;which<3;++which){
        Fixture f;f.pack();f.tick();
        if(which==0){f.text(150,"17:501");f.text(148,"301:17");}
        if(which==1){f.add();f.text(150,"17:501");}
        if(which==2){f.add();f.text(148,"301:17");}
        f.tick(1200);check(!f.confirmed(),"each mandatory receipt is independent");
        f.tick(4000);check(!f.loot.failed()&&!f.loot.active()&&f.indeterminate()==1&&!f.confirmed(),"missing receipt expires, session goes on (KiemTheMobile#283)");f.tick(7000);check(f.sent.size()==1,"a partly answered drop is never picked again");
    }
    {
        Fixture f;f.pack();f.tick();f.add();f.text(148,"301:17");f.text(150,"17:501");f.text(148,"301:-1");f.tick(1200);
        check(f.confirmed()==1&&!f.loot.failed(),"server map cleanup after own removal is not an expiry");
    }
    for(const std::string extra:{"301:-1","301:99","301:17"}){
        Fixture f;f.pack();f.tick();f.add();f.text(148,"301:17");f.text(148,"301:-1");f.text(148,extra);f.text(150,"17:501");f.tick(1200);
        check(f.loot.failed()&&!f.confirmed(),"only one map cleanup may follow own removal");
    }
    for(const std::string recipient:{"-1","99"}){
        Fixture f;f.pack();f.tick();f.add();f.text(148,"301:"+recipient);f.text(150,"17:501");f.tick(1200);
        check(f.loot.failed()&&!f.confirmed()&&f.indeterminate()==1,"expiry/foreign removal cannot prove own pickup");
    }
    for(int what=0;what<4;++what){
        Fixture f;f.pack();f.tick();f.add();
        if(what==0)f.add();
        if(what==1){f.text(150,"17:501");f.text(150,"17:501");}
        if(what==2){f.text(148,"301:17");f.text(148,"301:17");}
        if(what==3)f.add(502,1,6002,17,0,5);
        f.text(148,"301:17");f.text(150,"17:501");f.tick(1200);
        check(f.loot.failed()&&!f.confirmed(),"duplicate/conflicting bag or identity receipt fails closed");
    }
    // KiemTheMobile#359: trong lúc chờ nhặt, server cập nhật món khác (428), gửi lại túi (237) hoặc báo túi đầy (131, -3).
    for(int when=0;when<3;++when){
        Fixture f;check(f.receiver.world.goods.storage.replace(0,{bag_row(5001,502)}),"other item in bag");f.pack();f.tick();
        const auto update=[&]{
            auto raw=s::encode_message(*f.schema,"goods_data",{{1,{I(5001)}},{2,{I(502)}},{10,{I(1)}}});check(bool(raw),"actual428 source schema");
            auto event=f.receiver.world.receive({428,*raw},*f.schema,true);check(event.goods.reload,"428 updates another bag item");
            f.loot.observe(428,event,f.receiver.world,f.id,1100,*raw);
        };
        if(when==0)update();f.add();if(when==1)update();f.text(148,"301:17");f.text(150,"17:501");if(when==2)update();f.tick(1200);
        check(!f.loot.failed()&&f.confirmed()==1,"update of another item does not break the pickup");
    }
    // KiemTheMobile#283: Survival vừa hỏi cả túi (237) rồi bot nhặt đồ. Túi mới đổi vị trí và số món cũ; lần nhặt vẫn được nhận.
    for(int when=0;when<2;++when)for(const bool stack:{false,true}){
        Fixture f(true);f.pack();f.tick();
        const auto sorted=[&](std::vector<s::Object> rows){
            check(f.receiver.world.goods.storage.replace(0,std::move(rows)),"sorted bag");
            ktmcore::session::WorldEvent event;event.goods.reload=true;f.loot.observe(237,event,f.receiver.world,f.id,1100,{});};
        const auto take=[&](int index){if(stack)f.change(when?5:4,5001,index);else f.add();};
        if(when==0){sorted({bag_row(5001,501,3,9)});take(9);}
        else{take(3);if(stack)sorted({bag_row(5001,501,5,9)});else sorted({bag_row(5001,501,4,9),bag_row(6001,501,1,10)});}
        f.text(148,"301:17");f.text(150,"17:501");f.tick(1200);
        check(!f.loot.failed()&&f.confirmed()==1,"sorted bag does not break the pickup");
    }
    for(const bool full:{false,true}){
        Fixture f;f.pack();f.tick();ktmcore::session::WorldEvent event;
        if(full)event.goods.refusal=ktmcore::protocol::StorageRefusal::bag_full;else event.goods.reload=true;
        f.loot.observe(full?131:237,event,f.receiver.world,f.id,1100,{});f.tick(1200);check(!f.loot.failed()&&f.loot.active(),"reload or refusal keeps waiting");
        f.tick(4000);check(!f.loot.failed()&&!f.loot.active()&&f.indeterminate()==1&&f.sent.size()==1,"no receipt: closed at deadline, bot goes on");
        for(const std::uint64_t later:{7000,12000,20000})f.tick(later);
        check(!f.loot.failed()&&f.sent.size()==(full?1u:2u),"a refused drop is skipped; silence allows one more try");
    }
    for(int which=0;which<5;++which){
        Fixture f;f.pack();f.tick();auto stale=f.id;
        if(which==0)stale.bot_id+="x";if(which==1)stale.world_id+="x";if(which==2)++stale.role_id;
        if(which==3)++stale.lease_epoch;if(which==4)++stale.connection_generation;
        const auto body=std::string("17:501");
        f.loot.observe(150,{},f.receiver.world,stale,1100,{reinterpret_cast<const std::uint8_t*>(body.data()),body.size()});
        f.add();f.text(148,"301:17");f.tick(1200);check(!f.confirmed(),"all five authority fields fence incoming receipt");
        f.text(150,"17:501",1201);f.tick(1202);check(f.confirmed()==1,"current exact authority can finish");
    }
    for(int which=0;which<5;++which){
        Fixture f;f.pack();f.tick();
        if(which==0)f.id.bot_id+="x";if(which==1)f.id.world_id+="x";if(which==2)++f.id.role_id;
        if(which==3)++f.id.lease_epoch;if(which==4)++f.id.connection_generation;
        f.tick(1200);check(f.loot.failed()&&!f.confirmed()&&f.indeterminate()==1,"poll authority change does not clear unresolved action");
    }
    for(bool incoming:{false,true}){
        Fixture f;f.pack();f.tick();
        if(incoming){f.complete(false,4000);}else{f.add();f.text(148,"301:17");f.text(150,"17:501");f.tick(4000);}
        check(!f.loot.failed()&&!f.confirmed()&&f.indeterminate()==1,"receipt or host verification exactly at deadline is too late");
    }
    for(int which=0;which<5;++which){
        Fixture f(true);f.pack();f.tick();
        if(which==0)f.change(6);if(which==1)f.change(5,5001,4);if(which==2)f.change(5,5001,3,0);
        if(which==3)f.add(501,2);if(which==4)f.add(502);
        f.text(148,"301:17");f.text(150,"17:501");f.tick(1200);
        check(f.loot.failed()&&!f.confirmed(),"count, instance index, positive marker and GoodsID checked");
    }
    {
        Fixture f;f.pack();f.tick();f.text(150,"99:501");f.text(148,"999:17");f.complete();
        check(f.confirmed()==1,"unrelated identity traffic does not supply or corrupt proof");
    }
    {
        Fixture f;f.pack();f.tick();f.text(150,"17:502");f.tick(1200);check(f.loot.failed()&&!f.confirmed(),"wrong own echo rejected");
    }
    {
        Fixture f;f.pack();f.tick();f.receiver.world.character.role.set(12,6);f.tick(1200);
        check(f.loot.failed()&&!f.confirmed(),"same generation map change invalidates pickup");
    }
    {
        Fixture f;f.pack();f.tick();f.loot.interrupted(f.finish());f.tick(5000);
        check(f.loot.failed()&&f.indeterminate()==1&&f.sent.size()==1,"disconnect never auto-reconciles or replays");
    }
    {
        Fixture f;f.pack();f.admit=false;f.tick();check(f.loot.failed()&&f.sent.empty()&&f.outcomes.empty(),"failed durable admission never sends");
    }
    {
        Fixture f;f.pack();f.send_ok=false;f.tick();f.tick(4000);
        check(f.loot.failed()&&f.indeterminate()==1&&f.sent.size()==1,"ambiguous send failure retained once");
    }
    {
        Fixture f;f.pack();f.tick();f.finish_ok=false;f.complete();f.tick(2000);
        check(f.loot.failed()&&!f.confirmed()&&f.sent.size()==1,"journal completion rejection blocks further gameplay");
    }
    {
        Fixture f;f.pack(17,1,501,500);auto far=f.tick();
        check(far.handled&&far.approach&&f.admissions.empty()&&f.sent.empty(),"approach uses parent move before admission");
        f.receiver.world.character.role.set(13,490);f.tick(1600);f.complete(false,1700);check(f.confirmed()==1,"replan current source pack after approach");
    }
    for(int kind=0;kind<6;++kind){
        Fixture f;
        if(kind==0)f.pack(99);if(kind==1)f.pack(17,0);if(kind==2)f.pack(17,1,502);
        if(kind==3)f.pack(17,1,501,110,301,1);
        if(kind==4){f.pack();f.owns=false;}if(kind==5){f.pack();f.resync=true;}
        f.tick();check(f.sent.empty()&&f.admissions.empty(),"unsupported pack or worker authority does not dispatch");
    }
    {
        Fixture f;f.pack();f.tick(1000,false);check(f.sent.empty(),"occupied parent slot prevents loot admission");f.tick(1001);check(f.sent.size()==1,"empty parent slot admits");
    }
    {
        Fixture f;f.pack();f.policy.max_requests=1;f.tick();f.complete();f.pack(17,1,501,110,302);f.tick(2000);
        check(f.sent.size()==1,"configured request budget bounds pickup attempts");
    }
    {
        Fixture f;f.pack();f.tick();f.complete();f.pack(17,1,501,110,302);f.tick(1699);
        check(f.sent.size()==1,"source700ms request interval enforced");f.tick(1700);check(f.sent.size()==2,"next distinct pack may be admitted after interval");
    }
    {
        Fixture f(true);f.receiver.world.character.role.set(25,1);f.pack();f.tick();
        check(f.sent.empty()&&f.admissions.empty(),"source BagNum capacity applies below core100, even when stack has room");
    }
    {
        Fixture f;std::vector<s::Object> bag;for(int n=0;n<100;++n)bag.push_back(bag_row(1000+n,502,1,n));
        check(f.receiver.world.goods.storage.replace(0,std::move(bag)),"full bag source-shaped fixture");f.pack();f.tick();check(f.sent.empty(),"existing core full-bag selection gate retained");
    }
    std::cout<<"B1 ground-loot host real-Codec synthetic PASS checks="<<checks<<"\n";
}
