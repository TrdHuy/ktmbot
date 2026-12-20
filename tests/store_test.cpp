#include "../src/persistence/store.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>
namespace db=ktmbot::persistence;
void req(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
    auto path=std::filesystem::temp_directory_path()/("ktmbot-store-test-"+std::to_string(getpid())+".sqlite");
    std::filesystem::remove(path);
    try{
        {db::Store a(path.string());db::Store b(path.string());
        a.register_bot({"bot01","qa","helpers","qaacc01","eco"});
        req(a.bot("bot01")->role==0,"new bot role must be unallocated");
        bool duplicate=false;try{b.register_bot({"bot02","qa","helpers","qaacc01","eco"});}catch(...){duplicate=true;}
        req(duplicate,"unique account enforced");
        a.desired("bot01","online");req(b.bot("bot01")->desired=="online","desired persisted");
        req(a.update_role("bot01",200001),"role save");req(!b.update_role("bot01",200002),"role mismatch must be fenced");
        auto first=a.acquire("bot01","worker1",1200);req(first.granted&&first.epoch==1,"first lease");
        req(!b.acquire("bot01","worker2",1200).granted,"lease exclusive");
        req(a.renew("bot01",first,1200),"lease renewal");req(a.holds("bot01",first),"lease should hold");
        a.release("bot01",first);
        // Generations survive release/reacquire and fence any previous owner.
        auto next=b.acquire("bot01","worker2",1200);req(next.granted&&next.epoch>first.epoch,"second acquire increments epoch");
        req(!a.holds("bot01",first),"old owner invalid after release");
        b.release("bot01",next);
        // Pause then resume in one worker starts a new session: reusing the epoch would reuse intent IDs.
        auto again=b.acquire("bot01","worker2",1200);
        req(again.granted&&again.epoch>next.epoch&&!b.holds("bot01",next),"same worker reacquire after release increments epoch");
        auto held=b.acquire("bot01","worker2",1200);req(held.granted&&held.epoch==again.epoch,"acquire of a held lease keeps its epoch");
        b.release("bot01",again);
        a.config_set("world","qa","max_sessions","10");
        a.config_set("world","qa","hard_deny","pvp,trading");
        a.config_set("profile","eco","decision_per_minute","20");
        a.config_set("profile","social","memory_events","256");
        a.config_set("group","helpers","decision_per_minute","50");
        a.config_set("bot","bot01","decision_per_minute","75");
        a.config_set("bot","bot01","max_sessions","1000");
        a.config_set("bot","bot01","pvp","full");
        auto config=a.effective(*a.bot("bot01"));
        req(config.at("decision_per_minute").value=="75","override order");
        req(config.at("max_sessions").value=="10","world cap enforced");
        req(config.at("hard_deny").value=="pvp,trading","hard deny configured");
        req(config.at("pvp").value=="disabled","hard-deny overrides bot policy");
        req(config.at("decision_per_minute").origin=="bot:bot01","config origin");
        a.config_set("group","helpers","profile","social");
        config=a.effective(*a.bot("bot01"));
        req(config.at("profile").value=="social","group selects profile");
        req(config.at("memory_events").value=="256","new preset applied on group override");
        a.config_set("group","helpers","max_sessions","4");
        config=a.effective(*a.bot("bot01"));
        req(config.at("max_sessions").value=="10","world ceiling remains hard over bot override");
        bool rejected=false;try{a.config_set("bot","bot01","hard_deny","", "admin");}catch(...){rejected=true;}
        req(rejected,"hard deny only world");
        rejected=false;try{a.config_set("world","qa","max_sessions","-1","admin",true);}catch(...){rejected=true;}
        req(rejected,"dry-run rejects invalid config");
        // Per-bot gameplay behavior: validated by the manager, read live by the worker.
        a.config_set("world","qa","food_min","3");
        a.config_set("bot","bot01","food_min","6");
        a.config_set("bot","bot01","food_money","bound_then_silver");
        a.config_set("bot","bot01","revive","disabled");
        a.config_set("bot","bot01","potion_hp","55");
        config=a.effective(*a.bot("bot01"));
        req(config.at("food_min").value=="6"&&config.at("food_min").origin=="bot:bot01","bot behavior overrides world");
        {std::map<std::string,std::string> values;for(const auto& [k,v]:config)values[k]=v.value;
         auto b=ktmbot::contracts::Behavior::from(values);
         req(b.food_min==6&&b.food_silver&&!b.revive&&b.potion_hp==55&&b.food_batch==5&&b.food_eat,"worker reads effective behavior with defaults");}
        for(auto [k,v]:std::initializer_list<std::pair<const char*,const char*>>{
                {"food_min","51"},{"food_min","-1"},{"food_batch","0"},{"food_money","gold"},{"potion_hp","100"},
                {"revive","yes"},{"revive_per_hour","61"},{"food_min","5x"},{"food_min",""}}){
            rejected=false;try{a.config_set("bot","bot01",k,v);}catch(...){rejected=true;}
            req(rejected,"invalid behavior value rejected");
        }
        {std::string why;try{a.config_set("bot","bot01","food_min","99");}catch(const std::exception& e){why=e.what();}
         req(why=="food_min phải là số nguyên từ 0 đến 50","behavior rejection is explained in Vietnamese");}
        a.config_unset("bot","bot01","food_min");
        config=a.effective(*a.bot("bot01"));
        req(config.at("food_min").value=="3"&&config.at("food_min").origin=="world:qa","reset falls back to the world value");
        a.config_unset("bot","bot01","food_min");   // nothing to reset: no-op
        rejected=false;try{a.config_unset("bot","bot01","max_sessions");}catch(...){rejected=true;}
        req(rejected,"only behavior/trace settings can be reset");
        req(a.audit_count()>=5,"audit captured");
        req(a.start_intent("bot01","enhance_0001","enhance","money=100;xt=4"),"new intent");
        req(!b.start_intent("bot01","enhance_0001","enhance","money=100;xt=4"),"duplicate request blocked");
        a.intent_status("bot01","enhance_0001","indeterminate");
        req(a.unresolved_intents("bot01").size()==1,"ambiguous action persists");
        b.intent_status("bot01","enhance_0001","confirmed","server-item-level-8");
        req(b.unresolved_intents("bot01").empty(),"authoritative resolution closes intent");
        }
        {db::Store rest(path.string());req(rest.bot("bot01")->role==200001,"role persistent");
         req(rest.effective(*rest.bot("bot01")).at("decision_per_minute").value=="75","config persistent");}
        std::filesystem::remove(path);std::filesystem::remove(path.string()+"-wal");std::filesystem::remove(path.string()+"-shm");
        std::cout<<"store-test=PASS identity=PASS config=PASS lease=PASS persistence=PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"store-test=FAIL "<<e.what()<<"\n";return 1;}
}
