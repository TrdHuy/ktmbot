#include "../../src/gameplay/inventory/observed.hpp"
#include "../../src/gameplay/economy/transactions.hpp"
#include "../../src/gameplay/crafting/quotes.hpp"
#include <cassert>
#include <iostream>
#include <limits>

using namespace ktmbot;
using namespace ktmbot::gameplay;
static int checks=0;
static void need(bool yes,const char* reason){++checks;if(!yes){std::cerr<<"FAIL "<<reason<<"\n";std::exit(1);}}
static contracts::SessionIdentity owner(){return {"b4-qa","qa",200001,1,1};}
static inventory::Assets state(){
    inventory::Assets s;
    s.session=owner();s.sequence=10;s.server_observed=s.full_bag=s.full_wallet=s.full_equipment=true;
    s.resync_required=false;s.bag_capacity=12;s.money={{0,1000},{1,500}};s.energy={{0,150}};
    s.items={{11,{11,101,1,0,3,0,2,0,true}}, // worn gear
             {12,{12,102,1,0,-1,0,0,1,true}},// candidate
             {13,{13,201,4,0,-1,0,0,2,false}},
             {14,{14,202,5,0,-1,1,0,3,false}}};
    return s;
}
static contracts::ProtocolRequest request(std::string id,contracts::SessionIdentity who=owner()){
    return {std::move(who),"economy.shop.buy",std::move(id),9000,true};
}
static economy::Policy policy(){return {true,{{0,600},{1,300}},1};}
static economy::Quote shop(){
    crafting::ShopOffer offer{5,9,301,0,100,50,2,"config-sha",true};
    auto q=crafting::plan_purchase(offer);need(q.has_value(),"known shop offer");return *q;
}
int main(){
    auto s=state();need(s.complete_for(owner()),"complete server snapshot");
    auto stale=owner();stale.connection_generation++;
    need(!s.complete_for(stale),"reject old generation");
    auto bad=s;bad.resync_required=true;need(!bad.complete_for(owner()),"reject partial resync");
    need(s.bag_count(201)==4 && s.bag_count(202,true)==0,"material and bound counting");
    need(s.has_bag_slots(9) && !s.has_bag_slots(10),"bag capacity observed");
    need(economy::afford(s,owner(),shop(),policy()).allowed,"can afford server offer");
    auto restricted=policy();restricted.permitted=false;
    need(!economy::afford(s,owner(),shop(),restricted).allowed,"world hard-deny");
    restricted=policy();restricted.spending_limit.clear();
    need(!economy::afford(s,owner(),shop(),restricted).allowed,"no spending budget means no spending");
    auto overpriced=crafting::ShopOffer{5,9,301,0,std::numeric_limits<std::int64_t>::max(),50,2,"sha",true};
    need(!crafting::plan_purchase(overpriced),"no cost integer overflow");
    auto missing=s;missing.money.clear();
    need(!economy::afford(missing,owner(),shop(),policy()).allowed,"unknown currency never free");
    inventory::BuildEvaluator evaluator=[](const inventory::Item& item)->std::optional<inventory::BuildScore>{
        if(item.template_id==101)return inventory::BuildScore{40,3,true};
        if(item.template_id==102)return inventory::BuildScore{60,3,true};
        return std::nullopt;
    };
    need(!inventory::choose_upgrade(s,owner(),{},true,"B3-sha"),"missing B3 callback blocked");
    need(!inventory::choose_upgrade(s,owner(),evaluator,false,"B3-sha"),"unverified build blocked");
    auto choice=inventory::choose_upgrade(s,owner(),evaluator,true,"B3-sha");
    need(choice && choice->db_id==12 && choice->slot==3 && choice->improvement==20,"B3-driven equipment choice");
    auto naked=s;naked.items.erase(11);
    need(!inventory::choose_upgrade(naked,owner(),evaluator,true,"B3-sha"),
         "naked character requires B3 empty-slot scoring");
    auto first_piece=inventory::choose_upgrade(naked,owner(),evaluator,true,"B3-sha",
        [](std::int64_t slot)->std::optional<std::int64_t>{
            return slot==3 ? std::optional<std::int64_t>{0} : std::nullopt;
        });
    need(first_piece && first_piece->db_id==12 && first_piece->improvement==60,
         "level-1 naked bot can equip with verified B3 empty-slot score");
    crafting::Recipe recipe{45,8,2,400,0,20,{{201,3,false}},"gameserver-config-sha",true};
    auto craft=crafting::plan_recipe(recipe,{8,2,true},s);
    need(craft && economy::afford(s,owner(),*craft,policy()).allowed,"craft observed cost and skill");
    need(!crafting::plan_recipe(recipe,{8,1,true},s),"craft unknown eligibility blocked");
    auto empty=s;empty.items.erase(13);
    need(!economy::afford(empty,owner(),*craft,policy()).allowed,"craft with insufficient ingredients blocked");
    auto mix=recipe;mix.materials.push_back({202,2,true});
    auto mixed=crafting::plan_recipe(mix,{8,2,true},s);
    need(mixed && !economy::afford(s,owner(),*mixed,policy()).allowed,
         "mixed binding requirements enforce only marked material");
    auto all_unbound=s;all_unbound.items.at(14).binding=0;
    need(mixed && economy::afford(all_unbound,owner(),*mixed,policy()).allowed,
         "unbound requirement resolved with observed stock");
    auto no_recipe=recipe;no_recipe.runtime_config_verified=false;
    need(!crafting::plan_recipe(no_recipe,{8,2,true},s),"never fabricate GameServer config");
    crafting::EnhanceOffer enh{11,2,0,70,0,{{201,2,false}},"config-sha","forge:11:2",true,true};
    auto eq=crafting::plan_enhancement(enh,s);
    need(eq && economy::afford(s,owner(),*eq,policy()).allowed,"enhance cost observed");
    enh.current_forge=3;
    need(!crafting::plan_enhancement(enh,s),"stale enhancement level denied");
    crafting::TradeOffer trade{100,200002,0,100,true,true,false,{{13,1}},"config-sha"};
    need(!crafting::plan_trade_commit(trade),"trade peer lock required");
    trade.peer_locked=true;
    auto trade_quote=crafting::plan_trade_commit(trade);
    need(trade_quote.has_value() && economy::afford(s,owner(),*trade_quote,policy()).allowed,"two-lock trade ticket");
    trade.items.push_back({14,1});
    auto bound_trade=crafting::plan_trade_commit(trade);
    need(bound_trade && !economy::afford(s,owner(),*bound_trade,policy()).allowed,"bound goods not traded");
    auto sale=crafting::plan_sale({5,14,1,20,true,true,"config-sha"});
    need(sale && economy::afford(s,owner(),*sale,policy()).allowed,"bound NPC sale with verified lock-currency policy");
    sale->allow_bound_sale=false;
    need(!economy::afford(s,owner(),*sale,policy()).allowed,"bound NPC sale needs explicit server policy");
    economy::Journal ledger;
    need(ledger.prepare(request("buy-01"),shop(),s,policy()),"journal prepared before network send");
    need(!ledger.prepare(request("buy-duplicate"),shop(),s,policy()),"only one side effect per role");
    need(ledger.mark_sent(owner()),"sent exactly once");
    need(!ledger.mark_sent(owner()),"duplicate dispatch rejected");
    ledger.lost_ack();
    need(ledger.active()->phase==economy::Phase::needs_reconciliation,"lost ACK indeterminate");
    auto after=s;after.sequence=11;after.money[0]=800;
    after.items.emplace(99,inventory::Item{99,301,2,0,-1,0,0,4,false});
    need(!ledger.reconcile(after,{},owner(),policy()),"unmatched wallet/item delta cannot commit");
    need(ledger.active()->phase==economy::Phase::needs_reconciliation,"unmatched change must not retry");
    economy::ServerProof accepted{economy::ServerVerdict::committed,true,true,"gs-receipt-abc",shop().server_offer_key};
    need(ledger.reconcile(after,accepted,owner(),policy()),"server commit and asset increase");
    need(ledger.active()->phase==economy::Phase::confirmed && ledger.active()->evidence_ref=="gs-receipt-abc","confirmed evidence retained");
    need(ledger.archive_terminal(),"archive confirmed record");
    need(!ledger.archive_terminal(),"archive once only");
    need(ledger.prepare(request("forge-01"),*eq,s,policy()) && ledger.mark_sent(owner()),"prepare enhancement");
    ledger.lost_ack();
    auto spent=s;spent.sequence=12;spent.money[0]=930;spent.items.at(13).count-=2;
    economy::ServerProof failed{economy::ServerVerdict::failed,true,true,"gs-forge-fail",eq->server_offer_key};
    need(ledger.reconcile(spent,failed,owner(),policy()),"failed enhancement still spends assets");
    need(ledger.active()->phase==economy::Phase::failed && !ledger.retry_with(request("forgedup"),spent,policy()),"spent failure not repeated");
    need(ledger.archive_terminal(),"archive failed enhancement");
    need(ledger.prepare(request("buy-missing"),shop(),s,policy()) && ledger.mark_sent(owner()),"prepare missing ACK");
    ledger.lost_ack();
    auto still=s;still.sequence=13;
    need(!ledger.reconcile(still,{},owner(),policy()),"no delta is not proof of no execution");
    economy::ServerProof absent{economy::ServerVerdict::explicitly_not_executed,true,true,"gs-never-processed",shop().server_offer_key};
    need(ledger.reconcile(still,absent,owner(),policy()),"explicit server negative proof allows retry");
    need(ledger.active()->phase==economy::Phase::retry_permitted,"retry gated by authoritative absence");
    need(!ledger.retry_with(request("buy-missing"),still,policy()),"must use new intent on retry");
    need(ledger.retry_with(request("buy-new"),still,policy()),"retry new intent after reconciliation");
    need(ledger.active()->attempt==2 && ledger.mark_sent(owner()),"retry attempt tracked and sent");
    ledger.lost_ack();
    auto wrong=still;wrong.sequence=14;wrong.session=stale;
    need(!ledger.reconcile(wrong,accepted,owner(),policy()),"stale observed generation rejected");
    std::cout << "b4-transactions PASS checks=" << checks << " env=local-cpp-fixtures live-server=NOT_RUN\n";
}
