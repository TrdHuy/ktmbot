#include "../../libs/gametypes/src/contract/behavior.hpp"
#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace e=ktmbot::gameplay::economy;
namespace s=ktmcore::serialization;
namespace w=ktmbot::worker;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
static std::string policy_text(){
    return "buff 901\nbuff 902\nitem 501 901 1 0 15 15 1800000 "+std::string(64,'a')+"\nmap 35 501\n";
}
static s::Object bag_row(I db=5001,I item=501,I count=4){
    return {{1,{db}},{2,{item}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{count}},{10,{I(1)}},{11,{I(3)}}};
}
struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot;food","qa;world",17,2,3};
    struct Sent {int command;I id;};
    std::vector<Sent> sent;
    std::vector<c::ProtocolRequest> admitted;
    std::vector<std::string> before,evidence;
    unsigned indeterminate=0;
    bool admit=true,send_ok=true,resync=false,any_command=false;
    Driver(bool enabled=true){
        std::string error;
        auto tasks=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks>
<Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8"/>
</Tasks>)","synthetic-food-unit",error);
        check(bool(tasks),"fixture task metadata");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=3000;cfg.max_completed=1;
        cfg.grids.emplace(35,std::make_shared<const ktmbot::gameplay::movement::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},"synthetic"});
        if(enabled)cfg.food_policy=e::FoodPolicy::parse(policy_text());
        s::List active{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(0)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind(s::Object{{1,{I(17)}},{5,{I(5)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(100)}},{18,{I(100)}},{20,{I(100)}},{51,{I(1)}},
            {26,{std::move(active)}},{28,{std::move(skills)}}});
        check(receiver.world.goods.storage.replace(0,{bag_row()}),"fixture food bag");
        monster(101,150,16);monster(102,200,134);quest.bind(receiver.world,id,cfg);
    }
    void monster(I actor,I x,I hp){receiver.world.population.monsters[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{actor}},{6,{x}},{7,{I(100)}},{9,{hp}},{11,{I(2201)}},{12,{I(2)}}});}
    s::Bytes snapshot(std::optional<s::List> buffs={}){
        auto fields=receiver.world.character.role.fields;
        std::erase_if(fields,[](const auto& field){return field.first==27||field.first==36;});
        s::List bag;for(const auto& row:receiver.world.goods.storage.rows(0))bag.push_back(s::Value{row});
        fields.emplace_back(27,s::Value{std::move(bag)});
        if(buffs)fields.emplace_back(36,s::Value{std::move(*buffs)});
        auto bytes=s::encode_message(*schema,"role_data",fields);check(bool(bytes),"role snapshot encodes with real catalog");
        auto decoded=s::decode_message(*schema,"role_data",*bytes,{1});check(bool(decoded),"role snapshot decodes through core Codec");
        receiver.world.bind(std::move(*decoded));quest.bind(receiver.world,id,cfg);return *bytes;
    }
    c::CoreStateView view(std::uint64_t now=100)const{return {id,&receiver.world,now,resync};}
    c::WorkerBudget budget()const{return {id,1,0,4096,1,true,true,true};}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& outcome,const c::SessionIdentity& authority,const std::string& text,bool reconciled){
        check(!reconciled,"food/cast test never treats reconnect as original receipt");
        if(outcome.phase==c::RequestPhase::confirmed){check(c::same_authority(outcome.request.session,authority),"journal same authority");evidence.push_back(text);}
        else if(outcome.phase==c::RequestPhase::indeterminate)++indeterminate;
        return true;
    };}
    void tick(std::uint64_t now){quest.tick(cfg,view(now),budget(),receiver,*schema,now,
        [&](const c::ProtocolRequest& request,const std::string& text){if(admit){admitted.push_back(request);before.push_back(text);}return admit;},finish(),
        [&](int command,std::span<const std::uint8_t> body){
            if(any_command){sent.push_back({command,-1});return send_ok;}
            check(command==160||command==45009,"only ordinary food or cast packets");
            auto row=s::decode_message(*schema,command==160?"cs_spr_use_goods":"c2_g_use_skill",body);
            check(bool(row),"outgoing core packet decodes");I selected=-1;
            if(command==160){
                check(e::food_detail::number(*row,1)==id.role_id,"ordinary food packet owns role");
                auto list=ktmbot::gameplay::quest::wire::get<s::List>(*row,2);
                check(list&&list->size()==1,"one exact inventory instance per food action");selected=std::get<I>(list->front().data);
            }else selected=*e::food_detail::number(*row,3);
            sent.push_back({command,selected});return send_ok;
        });}
    ktmcore::session::WorldEvent receive(int command,s::Bytes bytes,std::uint64_t now=110){
        auto event=receiver.world.receive({command,std::move(bytes)},*schema,true);
        quest.observe(command,event,receiver.world,id,now);return event;
    }
    ktmcore::session::WorldEvent buff(I actor=17,I buff=901,I active=1,I level=1,I duration=1800000){
        auto bytes=s::encode_message(*schema,"g2_c_sprite_buff",{{1,{actor}},{2,{buff}},{3,{I(0)}},
            {4,{I(123456)}},{5,{duration}},{6,{level}},{7,{active}}});check(bool(bytes),"buff fixture encodes");
        auto raw=s::decode_fields(*bytes);check(raw&&!e::food_detail::number(*raw,3),"physical protobuf zero field omitted");
        return receive(45015,*bytes);
    }
    ktmcore::session::WorldEvent bag(int count=3,int db=5001,int site=0,int index=3){
        return receive(131,s::encode_direct(std::array<std::int32_t,8>{0,3,db,-1,site,count,index,0}));
    }
    void hit(I actor=101,I hp=6){
        auto ack=s::encode_message(*schema,"g2_c_use_skill_result",{{1,{I(19)}}});check(bool(ack),"cast ACK fixture");receive(45009,*ack);
        auto damage=s::encode_message(*schema,"skill_result",{{1,{I(17)}},{2,{actor}},{3,{I(4)}},{4,{I(10)}},{5,{hp}}});
        check(bool(damage),"cast hit fixture");receive(45014,*damage);
    }
    e::FoodUse plan(){
        e::FoodPlanner planner;auto result=planner.plan(*cfg.food_policy,view(),budget(),*schema,100);
        check(result.use.has_value()&&!result.hunt_allowed,"reviewed food plan prepared");return std::move(*result.use);
    }
};

static void policy_and_plan_tests(){
    check(e::FoodPolicy::parse(policy_text()).has_value(),"reviewed generic food metadata parses");
    for(const auto& text:std::vector<std::string>{"", "buff 901\n",policy_text()+"buff 901\n",policy_text()+"map 35 501\n",
        policy_text()+"map 6 999\n",policy_text()+"unknown 1\n","buff 901\nitem 501 901 1 0 15 15 0 "+std::string(64,'a')+"\nmap 35 501\n",
        "item 501 901 1 0 15 15 1800000 "+std::string(64,'a')+"\nmap 35 501\n",
        "buff 901\nitem 501 901 1 0 15 15 1800000 "+std::string(64,'a')+"\n"})
        check(!e::FoodPolicy::parse(text),"incomplete/duplicate/unreviewed policy rejected");
    Driver d;e::FoodPlanner planner;
    auto plan=planner.plan(*d.cfg.food_policy,d.view(),d.budget(),*d.schema,100);
    check(plan.use&&plan.use->before.db==5001&&plan.use->before.count==4,"core chooses observed instance/count");
    auto again=planner.plan(*d.cfg.food_policy,d.view(),d.budget(),*d.schema,101);
    check(!again.use&&!again.hunt_allowed,"core food timer preserved before any receipt");
    d.buff();auto present=planner.plan(*d.cfg.food_policy,d.view(),d.budget(),*d.schema,102);
    check(present.hunt_allowed&&!present.use,"authoritative active food prevents duplicate consumption");
    Driver other;other.buff(17,902);e::FoodPlanner other_plan;
    check(other_plan.plan(*other.cfg.food_policy,other.view(),other.budget(),*other.schema,100).hunt_allowed,
          "complete food buff set prevents use while another reviewed food buff exists");
    for(int mode=0;mode<6;++mode){
        Driver bad;
        if(mode==0)bad.receiver.world.character.role.set(16,0);
        if(mode==1)check(bad.receiver.world.goods.storage.replace(0,{}),"empty bag fixture");
        if(mode==2)bad.cfg.food_policy->permissions={{6,501}};
        if(mode==3)bad.cfg.food_policy->items.at(501).min_level=10;
        if(mode==4)bad.resync=true;
        if(mode==5)bad.cfg.food_policy->buffs.clear();
        e::FoodPlanner gate;auto result=gate.plan(*bad.cfg.food_policy,bad.view(),bad.budget(),*bad.schema,100);
        check(!result.use&&!result.hunt_allowed&&!result.reason.empty(),"missing authority/food/permission/metadata blocks with reason");
    }
    Driver choice;
    auto better=choice.cfg.food_policy->items.at(501);better.item=502;better.buff=902;better.life_growth=better.mana_growth=30;
    choice.cfg.food_policy->items.emplace(502,better);choice.cfg.food_policy->permissions.emplace(35,502);
    check(choice.receiver.world.goods.storage.replace(0,{bag_row(),bag_row(5002,502)}),"two reviewed foods fixture");
    check(choice.plan().before.db==5002,"existing core Consumables ranks explicit allowed foods");
}

static void receipt_tests(){
    for(bool bag_first:{false,true}){
        Driver d;auto use=d.plan();
        if(bag_first)use.observe(131,d.bag(),d.id);else use.observe(45015,d.buff(),d.id);
        check(!use.confirmed(d.view()),"one receipt cannot prove food use");
        if(bag_first)use.observe(45015,d.buff(),d.id);else use.observe(131,d.bag(),d.id);
        check(use.confirmed(d.view())&&!use.ambiguous(),"both exact receipts confirm in either order");
        auto newer=d.view();++newer.session.connection_generation;
        check(!use.confirmed(newer),"fresh reconnect snapshot is not original food receipt");
        check(use.receipt_fields().find(";bot-hex=626f743b666f6f64;")!=std::string::npos,"authority strings escaped for evidence");
    }
    Driver last;check(last.receiver.world.goods.storage.replace(0,{bag_row(5001,501,1)}),"singleton fixture");
    auto single=last.plan();single.observe(45015,last.buff(),last.id);single.observe(131,last.bag(0),last.id);
    check(single.confirmed(last.view())&&last.receiver.world.goods.storage.rows(0).empty(),"last item removal requires exact decrement receipt");
    for(const auto& mutate:std::vector<std::function<void(c::SessionIdentity&)>>{
        [](auto& a){a.bot_id+="x";},[](auto& a){a.world_id+="x";},[](auto& a){++a.role_id;},
        [](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}}){
        Driver d;auto use=d.plan();auto stale=d.id;mutate(stale);
        use.observe(45015,d.buff(),stale);use.observe(131,d.bag(),stale);
        check(!use.confirmed(d.view())&&!use.receipts_complete(),"all authority fields fence receipts despite matching current snapshot");
    }
    for(int wrong=0;wrong<3;++wrong){
        Driver d;auto use=d.plan();
        if(wrong==0)use.observe(45015,d.buff(18),d.id);
        if(wrong==1)use.observe(45015,d.buff(17,999),d.id);
        if(wrong==2){check(d.receiver.world.goods.storage.replace(0,{bag_row(),bag_row(5002)}),"other instance fixture");use.observe(131,d.bag(3,5002),d.id);}
        check(!use.receipts_complete()&&!use.confirmed(d.view()),"wrong actor/buff/DB cannot satisfy food receipt");
    }
    for(int conflict=0;conflict<8;++conflict){
        Driver d;auto use=d.plan();
        if(conflict==0)use.observe(131,d.bag(2),d.id);
        if(conflict==1)use.observe(131,d.bag(3,5001,1),d.id);
        if(conflict==2)use.observe(131,d.bag(3,5001,0,4),d.id);
        if(conflict==3)use.observe(45015,d.buff(17,901,1,2),d.id);
        if(conflict==4)use.observe(45015,d.buff(17,901,1,1,1800001),d.id);
        if(conflict==5)use.observe(45015,d.buff(17,901,0),d.id);
        if(conflict==6){auto event=d.buff();use.observe(45015,event,d.id);use.observe(45015,event,d.id);}
        if(conflict==7){ktmcore::session::WorldEvent reload;reload.goods.reload=true;use.observe(237,reload,d.id);}
        check(use.ambiguous()&&!use.confirmed(d.view()),"conflicting food effects remain unconfirmed");
    }
    Driver snapshot;auto use=snapshot.plan();snapshot.buff();snapshot.bag();
    check(!use.confirmed(snapshot.view()),"snapshot match alone never invents missing receipts");
    for(I duration:{I(1),I(900000),I(1799999)}){
        Driver d;auto shortened=d.plan();
        shortened.observe(45015,d.buff(17,901,1,1,duration),d.id);
        shortened.observe(131,d.bag(),d.id);
        check(shortened.ambiguous()&&!shortened.confirmed(d.view()),
              "shorter positive duration contradicts source creation duration despite exact bag decrement");
    }
}

static void role_snapshot_tests(){
    for(bool explicit_empty:{false,true}){
        Driver d;auto bytes=d.snapshot(explicit_empty?std::optional{s::List{}}:std::nullopt);
        auto raw=s::decode_fields(bytes);check(bool(raw),"raw role snapshot decodes");
        check(std::none_of(raw->begin(),raw->end(),[](const auto& field){return field.first==36;}),
              "absent and empty server repeated buff lists both omit physical field 36");
        const auto& fields=d.receiver.world.character.role.fields;
        check(std::any_of(fields.begin(),fields.end(),[](const auto& field){
            return field.first==36&&std::holds_alternative<std::monostate>(field.second.data);}),
              "real Codec exposes omitted buffer_data list as present monostate");
        d.tick(100);
        check(d.sent.size()==1&&d.sent[0].command==160&&d.sent[0].id==5001&&d.admitted.size()==1,
              "decoded no-buff snapshot admits one ordinary food use");
        d.bag();d.tick(120);check(d.sent.size()==1&&d.evidence.empty(),"decoded no-buff snapshot still requires both receipts");
        d.buff();d.tick(130);check(d.evidence.size()==1,"decoded no-buff food confirms only after bag and own buff");
        check(s::append_field(bytes,{36,std::uint64_t{0}}),"wrong wire-type fixture");
        check(!s::decode_message(*d.schema,"role_data",bytes,{1}),"wrong wire type cannot become an accepted absent buff list");
    }
    Driver active;++active.id.connection_generation;
    active.snapshot(s::List{s::Value{s::Object{{1,{I(901)}},{3,{I(1800000)}},{4,{I(1)}}}}});active.tick(100);
    check(active.sent.size()==1&&active.sent[0].command==45009&&active.admitted[0].capability_id!="b4.food.use",
          "fresh decoded snapshot with active food never consumes again");
    Driver unrelated;
    unrelated.snapshot(s::List{s::Value{s::Object{{1,{I(701)}},{3,{I(-1)}},{4,{I(1)}}}}});unrelated.tick(100);
    check(unrelated.sent.size()==1&&unrelated.sent[0].command==160,"unrelated permanent buff is not food or malformed food metadata");
    for(const auto& malformed:std::vector<s::Value>{s::Value{I(0)},s::Value{false},s::Value{std::string{}},
            s::Value{s::Object{}},s::Value{s::Bytes{}},s::Value{s::List{s::Value{I(0)}}}}){
        Driver bad;bad.snapshot();
        for(auto& [tag,value]:bad.receiver.world.character.role.fields)if(tag==36)value=malformed;
        e::FoodPlanner planner;auto plan=planner.plan(*bad.cfg.food_policy,bad.view(),bad.budget(),*bad.schema,100);
        check(!plan.use&&!plan.hunt_allowed&&plan.reason=="food buff snapshot malformed","non-null malformed buff container stays blocked");
        bad.tick(100);check(bad.sent.empty()&&bad.admitted.empty(),"malformed snapshot emits no food intent or packet");
    }
    const s::Value other{s::Object{{1,{I(701)}}}};
    for(const auto& malformed:std::vector<s::List>{
            {s::Value{s::Object{}}},{other,other},{s::Value{s::Object{{1,{I(901)}}}}},
            {s::Value{s::Object{{1,{I(901)}},{3,{I(1800000)}}}}},
            {s::Value{s::Object{{1,{I(901)}},{4,{I(1)}}}}}}){
        Driver bad;bad.snapshot(malformed);e::FoodPlanner planner;
        auto plan=planner.plan(*bad.cfg.food_policy,bad.view(),bad.budget(),*bad.schema,100);
        check(!plan.use&&!plan.hunt_allowed&&plan.reason=="food buff snapshot malformed",
              "decoded zero-ID, duplicate or incomplete food metadata stays blocked");
    }
    Driver stale;stale.snapshot();stale.resync=true;stale.tick(100);
    check(stale.sent.empty()&&stale.admitted.empty(),"no-buff snapshot never bypasses fresh authority gate");
}

static void main_quest_tests(){
    Driver d;d.tick(100);
    check(d.sent.size()==1&&d.sent[0].command==160&&d.sent[0].id==5001,"food precedes first hunt cast");
    check(d.admitted[0].capability_id=="b4.food.use"&&d.before[0].find("task=117;map=35;item=501;db=5001;count-before=4;")==0,
          "food has one durable intent with exact baseline");
    d.tick(110);d.bag();d.tick(120);
    check(d.sent.size()==1&&d.evidence.empty(),"pending bag-only food blocks cast and resend");
    d.buff();d.tick(130);
    check(d.evidence.size()==1&&d.evidence[0].find(";count-after=3;consumed=1;")!=std::string::npos,"confirmed food records both effects");
    d.tick(140);check(d.sent.size()==2&&d.sent.back().command==45009&&d.sent.back().id==101,"hunt proceeds after both receipts");
    d.hit();d.tick(150);d.monster(102,110,134);d.buff(17,901,0);d.tick(160);
    check(d.sent.size()==2,"food absence does not bypass existing cooldown/core decision gate");
    d.tick(1100);d.tick(2100);
    check(d.sent.size()==3&&d.sent.back().command==160,"expired food starts one distinct use");
    d.buff();d.bag(2);d.tick(2110);d.tick(2120);
    check(d.sent.size()==4&&d.sent.back().command==45009&&d.sent.back().id==101,"food action preserves admitted hunt focus despite nearer competitor");
    check(d.admitted[0].intent_id!=d.admitted[2].intent_id&&!d.quest.failed(),"food renewal has separate intent without resetting hunt state");

    Driver off(false);off.tick(100);check(off.sent.size()==1&&off.sent[0].command==45009,"absent optional food policy preserves old behavior");
    Driver already;already.buff();++already.id.connection_generation;already.quest.bind(already.receiver.world,already.id,already.cfg);already.tick(100);
    check(already.sent.size()==1&&already.sent[0].command==45009,"fresh reconnect with existing food buff never consumes again");
    Driver no_food;check(no_food.receiver.world.goods.storage.replace(0,{}),"missing food fixture");no_food.tick(100);
    check(no_food.sent.size()==1&&no_food.sent[0].command==45009&&!no_food.quest.failed(),
          "no food and no reviewed tavern: hunt continues, revival and potions stay the safety net");
    Driver no_eat;c::Behavior quiet;quiet.food_eat=false;no_eat.quest.set_behavior(quiet);no_eat.tick(100);
    check(no_eat.sent.size()==1&&no_eat.sent[0].command==45009,"auto-eat disabled hunts without consuming food");
    // A reviewed tavern offer for the same food on this map.
    auto tavern=[](Driver& d,I bound){
        d.any_command=true;
        e::QuestShopRule rule{35,6782,501,821,201,-31,1,100,std::string(64,'e'),"Thuc pham",0};
        d.cfg.food_shops.push_back(rule);rule.tab=21;rule.currency=1;rule.choice=-32;d.cfg.food_shops.push_back(rule);
        d.cfg.npcs.push_back({35,6782,{400,100}});
        d.cfg.limits={128,20,5};d.cfg.search_limit=2000;d.cfg.move_wait_ms=30000;
        auto role=d.receiver.world.character.role.fields;role.emplace_back(41,s::Value{bound});role.emplace_back(50,s::Value{I(10)});
        auto bag=d.receiver.world.goods.storage.rows(0);std::vector<s::Object> rows(bag.begin(),bag.end());
        d.receiver.world.bind(std::move(role));check(d.receiver.world.goods.storage.replace(0,rows),"keep fixture bag");
        d.quest.bind(d.receiver.world,d.id,d.cfg);
    };
    Driver restock;tavern(restock,1000);check(restock.receiver.world.goods.storage.replace(0,{}),"empty bag");
    restock.tick(100);
    check(!restock.sent.empty()&&restock.sent[0].command!=45009&&restock.sent[0].command!=160,
          "empty bag with a reviewed tavern goes to buy food before hunting");
    Driver low;tavern(low,1000);c::Behavior strict;strict.food_min=5;low.quest.set_behavior(strict);low.tick(100);
    check(!low.sent.empty()&&low.sent[0].command!=45009,"fewer portions than the bot minimum triggers a restock");
    Driver enough;tavern(enough,1000);enough.tick(100);
    check(!enough.sent.empty()&&enough.sent[0].command==160,"enough portions: eat and hunt without a trip");
    Driver off_buy;tavern(off_buy,1000);c::Behavior nobuy;nobuy.food_buy=false;off_buy.quest.set_behavior(nobuy);
    check(off_buy.receiver.world.goods.storage.replace(0,{}),"empty bag");off_buy.tick(100);
    check(off_buy.sent.size()==1&&off_buy.sent[0].command==45009,"auto-buy disabled never leaves the hunt");
    Driver poor;tavern(poor,4);check(poor.receiver.world.goods.storage.replace(0,{}),"empty bag");poor.tick(100);
    check(poor.sent.size()==1&&poor.sent[0].command==45009,"not enough bound silver for one batch: hunt continues");
    Driver silver;tavern(silver,4);c::Behavior either;either.food_silver=true;silver.quest.set_behavior(either);
    check(silver.receiver.world.goods.storage.replace(0,{}),"empty bag");silver.tick(100);
    check(silver.sent.size()==1&&silver.sent[0].command==45009,"bound_then_silver with no silver either keeps hunting");
    Driver rich;tavern(rich,4);rich.quest.set_behavior(either);
    {auto role=rich.receiver.world.character.role.fields;role.emplace_back(7,s::Value{I(500)});
     auto bag=rich.receiver.world.goods.storage.rows(0);(void)bag;rich.receiver.world.bind(std::move(role));
     check(rich.receiver.world.goods.storage.replace(0,{}),"empty bag");rich.quest.bind(rich.receiver.world,rich.id,rich.cfg);}
    rich.tick(100);
    check(!rich.sent.empty()&&rich.sent[0].command!=45009,"bound silver short but silver allowed and present: go restock");
    Driver refused;refused.admit=false;refused.tick(100);
    check(refused.quest.failed()&&refused.sent.empty()&&refused.admitted.empty(),"journal refusal sends no food");
    Driver send_failure;send_failure.send_ok=false;send_failure.tick(100);send_failure.tick(5000);
    check(send_failure.quest.failed()&&send_failure.sent.size()==1&&send_failure.indeterminate==1,"food send failure is indeterminate without replay");
    Driver lost;lost.tick(100);lost.bag();lost.tick(3100);lost.tick(6000);
    check(lost.quest.failed()&&lost.indeterminate==1&&lost.sent.size()==1,"missing own buff receipt fails without replay");
    Driver conflict;conflict.tick(100);conflict.buff();conflict.bag(2);conflict.tick(120);conflict.tick(5000);
    check(conflict.quest.failed()&&conflict.indeterminate==1&&conflict.sent.size()==1,"conflicting food receipt fails without replay");
    Driver reconnect;reconnect.tick(100);++reconnect.id.connection_generation;
    reconnect.quest.bind(reconnect.receiver.world,reconnect.id,reconnect.cfg);reconnect.tick(200);reconnect.tick(5000);
    check(reconnect.quest.failed()&&reconnect.indeterminate==1&&reconnect.sent.size()==1,"generation change cannot retry pending food");
    Driver shortened;shortened.tick(100);shortened.buff(17,901,1,1,1799999);shortened.bag();shortened.tick(120);shortened.tick(5000);
    check(shortened.quest.failed()&&shortened.indeterminate==1&&shortened.sent.size()==1&&shortened.evidence.empty(),
          "short food duration leaves the durable action indeterminate without replay");
}

int main(){try{policy_and_plan_tests();receipt_tests();role_snapshot_tests();main_quest_tests();
    std::cout<<"b4-food=PASS checks="<<checks<<" (synthetic unit/integration)\n";return 0;
}catch(const std::exception& ex){std::cerr<<"b4-food=FAIL "<<ex.what()<<'\n';return 1;}}
