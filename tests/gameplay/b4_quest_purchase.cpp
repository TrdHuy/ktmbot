#include "gameplay/economy/quest_purchase.hpp"
#include <iostream>
#include <stdexcept>
using namespace ktmbot;
namespace e=gameplay::economy;
namespace s=ktmcore::serialization;
static s::Value n(std::int64_t i){return s::Value{i};}
static void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){try{
    ktmcore::session::World w;
    w.bind({{1,n(7)},{5,n(4)},{12,n(6)},{25,n(60)},{41,n(1250)},{7,n(0)}});
    const contracts::SessionIdentity id{"bot","qa",7,1,1};
    const contracts::CoreStateView view{id,&w,10,false};
    const contracts::ProtocolRequest request{id,"main.quest.buy-item","purchase-1",1000,true};
    const e::QuestShopRule rule{6,6782,128,821,201,-31,1,100,std::string(64,'a'),"Food"};
    s::Object offer{{1,n(821)},{2,n(128)}};
    for(int tag:{5,7,8,9,10,11,12,13,14})offer.emplace_back(tag,n(-1));
    w.shop.open({{2,n(201)},{3,s::Value{s::List{{offer}}}},{4,n(0)},{5,n(0)}});
    auto plan=e::plan_quest_purchase(rule,view,request,2,10);
    check(bool(plan)&&plan->count==2&&plan->packet.opcode==128,"reviewed live shop quote");
    check(std::string(plan->packet.body.begin(),plan->packet.body.end())=="7:821:2:201:-1","wire shop offer, not template ID");
    auto wrong=rule;wrong.offer=128;check(!e::plan_quest_purchase(wrong,view,request,2,10),"template is not offer");
    wrong=rule;wrong.max_spend=1;check(!e::plan_quest_purchase(wrong,view,request,2,10),"spending cap");
    auto wrong_session=request;wrong_session.session.connection_generation++;
    check(!e::plan_quest_purchase(rule,view,wrong_session,2,10),"stale authority");
    auto item=[](int db,int count){return s::Object{{1,n(db)},{2,n(128)},{3,n(-1)},{4,n(0)},{7,n(0)},{9,n(count)},{10,n(1)},{11,n(0)}};};
    check(w.goods.storage.replace(0,{item(9,2)}),"server bag fixture");w.character.role.set(41,1248);
    check(!e::purchased(*plan,view,11),"deltas without correlated ACK insufficient");
    plan->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,1248,128};check(!e::purchased(*plan,view,11),"wrong receipt denied");
    plan->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,1248,821};check(e::purchased(*plan,view,11),"exact correlated cost+goods");
    w.character.role.set(41,1249);check(!e::purchased(*plan,view,11),"incorrect debit denied");
    w.shop.close();check(!e::reviewed_offer(rule,w.shop),"no stale closed shop");
    {   // Silver tavern (ShopTab.MoneyType 1): debit and remaining follow RoleData 7, not bound silver.
        ktmcore::session::World v;
        v.bind({{1,n(7)},{5,n(4)},{12,n(6)},{25,n(60)},{41,n(3)},{7,n(900)}});
        const contracts::CoreStateView sview{id,&v,10,false};
        auto silver=rule;silver.tab=21;silver.choice=-32;silver.currency=1;
        v.shop.open({{2,n(201)},{3,s::Value{s::List{{offer}}}},{4,n(0)},{5,n(0)}});
        check(!e::reviewed_offer(silver,v.shop),"bound-silver tab never satisfies a silver rule");
        v.shop.close();v.shop.open({{2,n(21)},{3,s::Value{s::List{{offer}}}},{4,n(1)},{5,n(0)}});
        check(e::reviewed_offer(silver,v.shop)&&!e::reviewed_offer(rule,v.shop),"silver tab matches only the silver rule");
        auto p=e::plan_quest_purchase(silver,sview,request,5,10);
        check(p&&p->count==5&&p->before_balance==900,"silver quote uses ordinary silver balance");
        check(v.goods.storage.replace(0,{item(9,5)}),"silver bag fixture");v.character.role.set(7,895);
        p->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,895,821};
        check(e::purchased(*p,sview,11),"silver purchase proven by silver remaining and bag");
        v.character.role.set(41,2);check(e::purchased(*p,sview,11),"bound silver is not part of silver proof");
        v.character.role.set(7,896);check(!e::purchased(*p,sview,11),"wrong silver debit denied");
        auto poor=silver;v.character.role.set(7,4);check(!e::plan_quest_purchase(poor,sview,request,10,10),"insufficient silver denied");
    }
    std::cout<<"b4-quest-purchase=PASS\n";return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}}
