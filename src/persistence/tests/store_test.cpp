#include "../store.hpp"
#include <sqlite3.h>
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
        // Khóa hành vi gameplay không còn lưu ở settings (file JSON qua manager, config/README.md).
        for(auto [k,v]:std::initializer_list<std::pair<const char*,const char*>>{
                {"food_min","3"},{"potion_hp","55"},{"revive","disabled"},{"main_quest","enabled"},
                {"activity_order","main_quest,army"},{"potion_hp_percent","50"}}){
            rejected=false;try{a.config_set("bot","bot01",k,v);}catch(...){rejected=true;}
            req(rejected,"behavior key rejected by settings");
        }
        // settings(): mọi dòng chưa hợp nhất, cho behavior-migrate.
        {auto rows=a.settings();
         req(rows.size()==10,"settings lists every stored row");
         req(rows.front().scope=="bot"&&rows.front().subject=="bot01"&&rows.front().key=="decision_per_minute"&&rows.front().value=="75",
             "settings sorted by scope, subject, key");
         bool group=false;for(const auto& r:rows)group|=r.scope=="group"&&r.key=="profile"&&r.value=="social";
         req(group,"settings keeps rows hidden by a higher layer");}
        // config_unset nhận mọi khóa đã lưu (migrate dọn dòng cũ); không có dòng thì không làm gì.
        a.config_set("bot","bot01","trace","enabled");
        a.config_unset("bot","bot01","trace");
        req(!a.effective(*a.bot("bot01")).contains("trace"),"unset removes the row");
        a.config_unset("bot","bot01","food_min");   // nothing to reset: no-op
        a.config_unset("bot","bot01","max_sessions");
        {auto m=a.effective(*a.bot("bot01")).at("max_sessions");req(m.value=="4"&&m.origin=="group:helpers","unset falls back to the group value");}
        // Audit behavior_set: ghi, đọc theo subject, đọc một dòng.
        {auto before=a.audit_count();
         auto id1=a.audit("behavior_set","bot:bot01","{\"n\":1}");
         auto id2=a.audit("behavior_set","world:qa","{\"n\":2}");
         auto id3=b.audit("behavior_set","bot:bot01","{\"n\":3}");
         req(id1<id2&&id2<id3&&a.audit_count()==before+3,"audit ids increase");
         auto rows=a.audits("behavior_set","bot:bot01",10);
         req(rows.size()==2&&rows[0].id==id3&&rows[1].id==id1&&rows[0].detail=="{\"n\":3}","audits newest first per subject");
         req(a.audits("behavior_set","",10).size()==3&&a.audits("behavior_set","",1).size()==1,"audits all subjects and limit");
         req(a.audits("register","",10).size()==1,"audits filter by action");
         auto one=a.audit_row(id2);
         req(one&&one->action=="behavior_set"&&one->subject=="world:qa"&&one->at_ms>0,"audit_row by id");
         req(!a.audit_row(id3+100),"missing audit row");
         rejected=false;try{(void)a.audit("","bot:bot01","x");}catch(...){rejected=true;}
         req(rejected,"audit needs action");}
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
        // Tìm việc đang chờ phải đi thẳng bằng chỉ mục, không đọc mọi thao tác cũ của bot (KiemTheMobile#414).
        {sqlite3* raw=nullptr;req(sqlite3_open(path.string().c_str(),&raw)==SQLITE_OK,"open for plan");
         auto plan=[&](const std::string& sql){std::string out;sqlite3_stmt* q=nullptr;
             req(sqlite3_prepare_v2(raw,("EXPLAIN QUERY PLAN "+sql).c_str(),-1,&q,nullptr)==SQLITE_OK,"plan");
             while(sqlite3_step(q)==SQLITE_ROW)out+=reinterpret_cast<const char*>(sqlite3_column_text(q,3));
             sqlite3_finalize(q);return out;};
         for(const char* sql:{"SELECT 1 FROM intents WHERE bot_id=? AND status IN ('pending','indeterminate') LIMIT 1",
                              "SELECT intent_id,status FROM intents WHERE bot_id=? AND status IN ('pending','indeterminate')",
                              "SELECT i.intent_id FROM intents i LEFT JOIN gameplay_intent_authority a ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id "
                              "WHERE i.bot_id=? AND i.status IN ('pending','indeterminate') ORDER BY i.at_ms,i.rowid"})
             req(plan(sql).find("idx_intent_open")!=std::string::npos,"open intents use the index");
         sqlite3_close(raw);}
        std::filesystem::remove(path);std::filesystem::remove(path.string()+"-wal");std::filesystem::remove(path.string()+"-shm");
        std::cout<<"store-test=PASS identity=PASS config=PASS lease=PASS persistence=PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"store-test=FAIL "<<e.what()<<"\n";return 1;}
}
