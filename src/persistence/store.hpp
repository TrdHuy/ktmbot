#pragma once
#include <sqlite3.h>
#include "contract/persistence.hpp"
#include "../../libs/gametypes/src/contract/protocol.hpp"
#include "../../libs/gametypes/src/contract/store.hpp"
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <chrono>
#include <utility>
#include <algorithm>
#include <regex>

namespace ktmbot::persistence {
inline std::int64_t current_ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(
       std::chrono::system_clock::now().time_since_epoch()).count();
}
inline void require(bool v, const std::string& reason){if(!v)throw std::runtime_error(reason);}
// Tên cũ cho code chưa chuyển (worker, test); kiểu thật nằm trong contract.
using Bot=contracts::BotRecord;
using Value=contracts::ConfigValue;
using Lease=contracts::Lease;
using AuditRow=contracts::AuditRow;
// Báo lỗi SQLite theo contract store.hpp (#275): bận thì StoreBusy, còn lại runtime_error; luôn kèm lý do của SQLite.
[[noreturn]] inline void fail(int rc,const std::string& what){
    const int primary=rc&0xff;
    if(primary==SQLITE_BUSY||primary==SQLITE_LOCKED)throw contracts::StoreBusy(what);
    throw std::runtime_error(what);
}
class Statement {
    sqlite3_stmt* stmt_=nullptr;
public:
    Statement(sqlite3* db,const char* sql){
        if(const int rc=sqlite3_prepare_v2(db,sql,-1,&stmt_,nullptr);rc!=SQLITE_OK)
           fail(rc,std::string("sqlite prepare: ")+sqlite3_errmsg(db));
    }
    Statement(const Statement&)=delete;Statement& operator=(const Statement&)=delete;
    ~Statement(){sqlite3_finalize(stmt_);}
    void text(int col,const std::string& value){require(sqlite3_bind_text(stmt_,col,value.c_str(),-1,SQLITE_TRANSIENT)==SQLITE_OK,"sqlite text bind");}
    void integer(int col,std::int64_t n){require(sqlite3_bind_int64(stmt_,col,n)==SQLITE_OK,"sqlite integer bind");}
    // SQLITE_ROW, SQLITE_DONE hoặc SQLITE_CONSTRAINT (nơi gọi nêu lý do); lỗi khác thì ném, để không nơi nào hiểu lỗi đọc là
    // "không có dòng nào".
    int step(){
        const int rc=sqlite3_step(stmt_);
        if(rc==SQLITE_ROW||rc==SQLITE_DONE)return rc;
        if((rc&0xff)==SQLITE_CONSTRAINT)return SQLITE_CONSTRAINT;
        fail(rc,std::string("sqlite step: ")+sqlite3_errmsg(sqlite3_db_handle(stmt_)));
    }
    std::string value(int col)const {const unsigned char* t=sqlite3_column_text(stmt_,col);return t?reinterpret_cast<const char*>(t):"";}
    std::int64_t number(int col)const{return sqlite3_column_int64(stmt_,col);}
};
class Store final : public contracts::Store {
    sqlite3* db_=nullptr;
    static bool token(std::string_view s){
        if(s.empty()||s.size()>64)return false;
        for(char c:s)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
        return true;
    }
    void exec(const char* sql){char* err=nullptr;int rc=sqlite3_exec(db_,sql,nullptr,nullptr,&err);
        if(rc!=SQLITE_OK){std::string why=err?err:"sqlite exec";sqlite3_free(err);fail(rc,why);}}
    struct Tx {
        Store& s;bool commit_=false;
        // BEGIN lỗi giữa chừng có thể đã mở giao dịch: đóng lại, nếu không mọi lần ghi sau đều hỏng.
        explicit Tx(Store& target):s(target){try{s.exec("BEGIN IMMEDIATE");}catch(...){undo();throw;}}
        void commit(){s.exec("COMMIT");commit_=true;}
        ~Tx(){if(!commit_)undo();}
        void undo(){if(!sqlite3_get_autocommit(s.db_))try{s.exec("ROLLBACK");}catch(...){}}
    };
    static std::string json(const std::string& text){
        static constexpr char hex[]="0123456789abcdef";
        std::string out="\"";
        for(unsigned char c:text){
            if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
            else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
            else out+=char(c);
        }
        return out+'"';
    }
    static AuditRow audit_of(const Statement& q){return AuditRow{q.number(0),q.number(1),q.value(2),q.value(3),q.value(4)};}
    static bool policy_value(const std::string& key,const std::string& value){
        const std::map<std::string,std::pair<int,int>> numeric{
            {"max_sessions",{1,100000}},{"decision_per_minute",{1,50000}},
            {"memory_events",{0,1000000}},{"llm_tokens_per_day",{0,10000000}},
            {"max_auth_inflight",{1,10000}},{"max_queued_bytes",{4096,16777216}},
            {"heartbeat_grace_ms",{1000,120000}},{"max_online",{0,100000}},
            {"play_seconds",{0,86400}}};
        if(auto it=numeric.find(key);it!=numeric.end()){
            try{size_t n=0;long long x=std::stoll(value,&n);return n==value.size()&&x>=it->second.first&&x<=it->second.second;}
            catch(...){return false;}
        }
        if(key=="pvp"||key=="trading"||key=="boss_contest")return value=="disabled"||value=="limited"||value=="full";
        if(key=="trace")return value=="enabled"||value=="disabled";
        if(key=="party")return value=="disabled"||value=="lead"||value=="join";
        if(key=="party_partner")return token(value);
        if(key=="profile")return token(value);
        if(key=="hard_deny")return value.size()<8192; // only enforced from world scope
        if(key=="chat_mode")return value=="rules"||value=="hybrid";
        if(key=="schedule")return value.size()<=256;
        // Khóa hành vi gameplay không lưu ở đây: file JSON qua manager (config/README.md).
        return false;
    }
public:
    explicit Store(const std::string& path){
        require(sqlite3_open_v2(path.c_str(),&db_,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr)==SQLITE_OK,"Cannot open BotStore");
        // Schema initialization can contend with another starting worker.
        // Allow a bounded startup wait; keep short runtime I/O waits afterwards.
        sqlite3_busy_timeout(db_,3000);
        exec("PRAGMA journal_mode=WAL");
        exec("PRAGMA foreign_keys=ON");
        exec("CREATE TABLE IF NOT EXISTS bots (id TEXT PRIMARY KEY,world TEXT NOT NULL,group_name TEXT NOT NULL,account TEXT NOT NULL UNIQUE,role_id INTEGER NOT NULL DEFAULT 0,profile TEXT NOT NULL DEFAULT 'eco',desired TEXT NOT NULL DEFAULT 'offline',status TEXT NOT NULL DEFAULT 'offline',updated_at INTEGER NOT NULL)");
        exec("CREATE TABLE IF NOT EXISTS leases (bot_id TEXT PRIMARY KEY REFERENCES bots(id) ON DELETE CASCADE,worker TEXT NOT NULL,epoch INTEGER NOT NULL,expires INTEGER NOT NULL)");
        exec("CREATE TABLE IF NOT EXISTS settings (scope TEXT NOT NULL,subject TEXT NOT NULL,key TEXT NOT NULL,value TEXT NOT NULL,revision INTEGER NOT NULL DEFAULT 0,PRIMARY KEY(scope,subject,key))");
        exec("CREATE TABLE IF NOT EXISTS config_history (revision INTEGER PRIMARY KEY AUTOINCREMENT,at_ms INTEGER NOT NULL,scope TEXT NOT NULL,subject TEXT NOT NULL,key TEXT NOT NULL,old_value TEXT,new_value TEXT,actor TEXT NOT NULL)");
        exec("CREATE TABLE IF NOT EXISTS audit (id INTEGER PRIMARY KEY AUTOINCREMENT,at_ms INTEGER NOT NULL,action TEXT NOT NULL,bot_id TEXT NOT NULL,detail TEXT NOT NULL)");
        exec("CREATE TABLE IF NOT EXISTS intents (bot_id TEXT NOT NULL REFERENCES bots(id),intent_id TEXT NOT NULL,operation TEXT NOT NULL,before_state TEXT NOT NULL,status TEXT NOT NULL,server_result TEXT NOT NULL DEFAULT '',at_ms INTEGER NOT NULL,PRIMARY KEY(bot_id,intent_id))");
        // Authority metadata for gameplay intents is additive: old A-stage journal rows
        // remain unresolved and block dispatch until explicitly reconciled.
        exec("CREATE TABLE IF NOT EXISTS gameplay_intent_authority (bot_id TEXT NOT NULL,intent_id TEXT NOT NULL,world TEXT NOT NULL,role_id INTEGER NOT NULL,lease_epoch INTEGER NOT NULL,connection_generation INTEGER NOT NULL,PRIMARY KEY(bot_id,intent_id),FOREIGN KEY(bot_id,intent_id) REFERENCES intents(bot_id,intent_id))");
        // Contract bản config đang chạy (config/README.md, "Bản đang chạy"): mỗi bot một dòng, worker ghi đè.
        exec("CREATE TABLE IF NOT EXISTS behavior_running (bot_id TEXT PRIMARY KEY,worker TEXT NOT NULL,sha TEXT NOT NULL,values_json TEXT NOT NULL,applied_ms INTEGER NOT NULL,checked_ms INTEGER NOT NULL,file_ok INTEGER NOT NULL,problems_json TEXT NOT NULL)");
        // Contract trí nhớ qua lần khởi động lại (KiemTheMobile#363).
        exec("CREATE TABLE IF NOT EXISTS bot_memory (bot_id TEXT NOT NULL REFERENCES bots(id) ON DELETE CASCADE,part TEXT NOT NULL,text TEXT NOT NULL,saved_ms INTEGER NOT NULL,PRIMARY KEY(bot_id,part))");
        exec("CREATE INDEX IF NOT EXISTS idx_bot_world_status ON bots(world,desired)");
        exec("CREATE UNIQUE INDEX IF NOT EXISTS idx_bot_role_unique ON bots(role_id) WHERE role_id>0");
        // Mỗi thao tác đều hỏi "bot còn việc nào đang chờ?". Không có chỉ mục này thì phải đọc mọi thao tác cũ của bot (KiemTheMobile#414).
        // Điều kiện phải viết y hệt các câu hỏi bên dưới thì SQLite mới dùng.
        exec("CREATE INDEX IF NOT EXISTS idx_intent_open ON intents(bot_id) WHERE status IN ('pending','indeterminate')");
        sqlite3_busy_timeout(db_,75);
    }
    ~Store(){sqlite3_close(db_);}
    Store(const Store&)=delete;Store& operator=(const Store&)=delete;
    void register_bot(const Bot& b) override{
        require(token(b.id)&&token(b.world)&&token(b.group)&&token(b.profile)&&token(b.account),"Invalid bot identity");
        Tx tx(*this);
        Statement s(db_,"INSERT INTO bots(id,world,group_name,account,profile,desired,status,updated_at) VALUES(?,?,?,?,?,'offline','offline',?)");
        s.text(1,b.id);s.text(2,b.world);s.text(3,b.group);s.text(4,b.account);s.text(5,b.profile);s.integer(6,current_ms());
        require(s.step()==SQLITE_DONE,"Cannot register bot: duplicate identity/account?");audit("register",b.id,b.account);tx.commit();
    }
    std::optional<Bot> bot(const std::string& id) override{
        Statement s(db_,"SELECT id,world,group_name,account,role_id,profile,desired,status FROM bots WHERE id=?");s.text(1,id);
        if(s.step()!=SQLITE_ROW)return {};
        return Bot{s.value(0),s.value(1),s.value(2),s.value(3),s.value(5),s.value(6),s.value(7),s.number(4)};
    }
    std::vector<Bot> bots(const std::string& world="") override{
        Statement s(db_,"SELECT id,world,group_name,account,role_id,profile,desired,status FROM bots WHERE (?='' OR world=?) ORDER BY id");s.text(1,world);s.text(2,world);
        std::vector<Bot> output;
        while(s.step()==SQLITE_ROW)output.push_back(Bot{s.value(0),s.value(1),s.value(2),s.value(3),s.value(5),s.value(6),s.value(7),s.number(4)});
        return output;
    }
    void desired(const std::string& id,const std::string& value) override{
        require(value=="online"||value=="paused"||value=="draining"||value=="offline","Invalid bot desired state");
        Tx tx(*this);
        Statement s(db_,"UPDATE bots SET desired=?,updated_at=? WHERE id=?");s.text(1,value);s.integer(2,current_ms());s.text(3,id);
        require(s.step()==SQLITE_DONE&&sqlite3_changes(db_)==1,"Bot does not exist");audit("desired",id,value);tx.commit();
    }
    bool update_role(const std::string& id,std::int64_t role) override{
        if(role<=0)return false;
        Tx tx(*this);
        Statement s(db_,"UPDATE bots SET role_id=?,updated_at=? WHERE id=? AND (role_id=0 OR role_id=?)");
        s.integer(1,role);s.integer(2,current_ms());s.text(3,id);s.integer(4,role);
        require(s.step()==SQLITE_DONE,"Could not save role");bool ok=sqlite3_changes(db_)==1;
        if(ok)audit("role",id,std::to_string(role));tx.commit();return ok;
    }
    void mark_status(const std::string& id,const std::string& status) override{
        Statement s(db_,"UPDATE bots SET status=?,updated_at=? WHERE id=?");s.text(1,status);s.integer(2,current_ms());s.text(3,id);
        require(s.step()==SQLITE_DONE,"Status write failed");
    }
    Lease acquire(const std::string& id,const std::string& worker,std::int64_t ttl_ms,std::int64_t max_world_online=100000) override{
        require(token(worker)&&ttl_ms>=500&&ttl_ms<=120000,"Invalid lease request");
        Tx tx(*this);
        Statement exists(db_,"SELECT id FROM bots WHERE id=?");exists.text(1,id);
        if(exists.step()!=SQLITE_ROW)return {};
        if(max_world_online>=0){
            Statement limited(db_,"SELECT COUNT(*) FROM leases l JOIN bots b ON l.bot_id=b.id WHERE b.world=(SELECT world FROM bots WHERE id=?) AND l.expires>? AND l.bot_id<>?");
            limited.text(1,id);limited.integer(2,current_ms());limited.text(3,id);
            require(limited.step()==SQLITE_ROW,"world limit count failed");
            if(limited.number(0)>=max_world_online)return {};
        }
        Lease lease{worker,1,current_ms()+ttl_ms,true};
        Statement cur(db_,"SELECT worker,epoch,expires FROM leases WHERE bot_id=?");cur.text(1,id);
        if(cur.step()==SQLITE_ROW){
            auto prior=cur.value(0);auto epoch=cur.number(1);auto expires=cur.number(2);
            if(prior!=worker && expires>current_ms())return {};
            lease.epoch=prior==worker&&expires>current_ms()?epoch:epoch+1;
        }
        Statement replace(db_,"INSERT INTO leases(bot_id,worker,epoch,expires) VALUES(?,?,?,?) ON CONFLICT(bot_id) DO UPDATE SET worker=excluded.worker,epoch=excluded.epoch,expires=excluded.expires");
        replace.text(1,id);replace.text(2,worker);replace.integer(3,lease.epoch);replace.integer(4,lease.expires);
        require(replace.step()==SQLITE_DONE,"Lease acquire failed");
        audit("acquire",id,worker+":"+std::to_string(lease.epoch));tx.commit();return lease;
    }
    bool renew(const std::string& id,const Lease& lease,std::int64_t ttl_ms) override{
        Statement s(db_,"UPDATE leases SET expires=? WHERE bot_id=? AND worker=? AND epoch=? AND expires<>0");
        // Quá hạn mà chưa ai nhận thì vẫn gia hạn được (#261); worker khác nhận thì worker/epoch đã đổi, đã trả thì expires=0.
        s.integer(1,current_ms()+ttl_ms);s.text(2,id);s.text(3,lease.worker);s.integer(4,lease.epoch);
        require(s.step()==SQLITE_DONE,"Lease renew failed");return sqlite3_changes(db_)==1;
    }
    bool holds(const std::string& id,const Lease& lease) override{
        Statement s(db_,"SELECT 1 FROM leases WHERE bot_id=? AND worker=? AND epoch=? AND expires>?");
        s.text(1,id);s.text(2,lease.worker);s.integer(3,lease.epoch);s.integer(4,current_ms());return s.step()==SQLITE_ROW;
    }
    std::map<std::string,std::string> memory(const std::string& bot) override{
        Statement s(db_,"SELECT part,text FROM bot_memory WHERE bot_id=?");s.text(1,bot);
        std::map<std::string,std::string> out;
        while(s.step()==SQLITE_ROW)out[s.value(0)]=s.value(1);
        return out;
    }
    bool put_memory(const std::string& bot,const Lease& lease,const std::string& part,const std::string& text) override{
        Tx tx(*this);
        if(!holds(bot,lease))return false;
        if(text.empty()){
            Statement s(db_,"DELETE FROM bot_memory WHERE bot_id=? AND part=?");s.text(1,bot);s.text(2,part);
            require(s.step()==SQLITE_DONE,"Memory delete failed");
        }else{
            Statement s(db_,"INSERT INTO bot_memory(bot_id,part,text,saved_ms) VALUES(?,?,?,?) ON CONFLICT(bot_id,part) DO UPDATE SET text=excluded.text,saved_ms=excluded.saved_ms");
            s.text(1,bot);s.text(2,part);s.text(3,text);s.integer(4,current_ms());
            require(s.step()==SQLITE_DONE,"Memory write failed");
        }
        tx.commit();return true;
    }
    void release(const std::string& id,const Lease& lease) override{
        // Retain the epoch across releases; a new owner must get a strictly
        // higher generation even after a clean stop (fencing tokens never reset).
        Statement s(db_,"UPDATE leases SET expires=0 WHERE bot_id=? AND worker=? AND epoch=?");
        s.text(1,id);s.text(2,lease.worker);s.integer(3,lease.epoch);require(s.step()==SQLITE_DONE,"Lease release failed");
    }
    void config_set(const std::string& scope,const std::string& subject,const std::string& key,
                    const std::string& value,const std::string& actor="operator",bool dry_run=false) override{
        require((scope=="world"||scope=="group"||scope=="bot"||scope=="profile") && token(subject)&&token(actor),"Invalid config scope/subject/actor");
        require(policy_value(key,value),"Invalid configuration key/value: "+key);
        if(key=="hard_deny")require(scope=="world","hard_deny only editable at world scope");
        if(dry_run)return;
        Tx tx(*this);
        std::string previous;
        Statement before(db_,"SELECT value FROM settings WHERE scope=? AND subject=? AND key=?");
        before.text(1,scope);before.text(2,subject);before.text(3,key);
        if(before.step()==SQLITE_ROW)previous=before.value(0);
        Statement log(db_,"INSERT INTO config_history(at_ms,scope,subject,key,old_value,new_value,actor) VALUES(?,?,?,?,?,?,?)");
        log.integer(1,current_ms());log.text(2,scope);log.text(3,subject);log.text(4,key);log.text(5,previous);log.text(6,value);log.text(7,actor);
        require(log.step()==SQLITE_DONE,"Config audit failed");auto rev=sqlite3_last_insert_rowid(db_);
        Statement update(db_,"INSERT INTO settings(scope,subject,key,value,revision) VALUES(?,?,?,?,?) ON CONFLICT(scope,subject,key) DO UPDATE SET value=excluded.value,revision=excluded.revision");
        update.text(1,scope);update.text(2,subject);update.text(3,key);update.text(4,value);update.integer(5,rev);
        require(update.step()==SQLITE_DONE,"Config update failed");tx.commit();
    }
    // Bỏ một dòng ghi đè để giá trị về lớp dưới; ghi lịch sử như một lần sửa. Nhận mọi khóa đã lưu, kể cả khóa hành vi
    // cũ, để behavior-migrate dọn bảng (manager chặn khóa của schema ở /config-reset).
    void config_unset(const std::string& scope,const std::string& subject,const std::string& key,const std::string& actor="operator") override{
        require((scope=="world"||scope=="group"||scope=="bot"||scope=="profile")&&token(subject)&&token(actor)&&token(key),"Invalid config scope/subject/key/actor");
        Tx tx(*this);
        Statement old(db_,"SELECT value FROM settings WHERE scope=? AND subject=? AND key=?");old.text(1,scope);old.text(2,subject);old.text(3,key);
        if(old.step()!=SQLITE_ROW){tx.commit();return;}
        auto previous=old.value(0);
        Statement log(db_,"INSERT INTO config_history(at_ms,scope,subject,key,old_value,new_value,actor) VALUES(?,?,?,?,?,NULL,?)");
        log.integer(1,current_ms());log.text(2,scope);log.text(3,subject);log.text(4,key);log.text(5,previous);log.text(6,actor);
        require(log.step()==SQLITE_DONE,"Config audit failed");
        Statement del(db_,"DELETE FROM settings WHERE scope=? AND subject=? AND key=?");del.text(1,scope);del.text(2,subject);del.text(3,key);
        require(del.step()==SQLITE_DONE,"Config reset failed");tx.commit();
    }
    void config_rollback(std::int64_t revision) override{
        Statement s(db_,"SELECT scope,subject,key,old_value FROM config_history WHERE revision=?");s.integer(1,revision);
        require(s.step()==SQLITE_ROW,"Config revision does not exist");
        auto scope=s.value(0),subject=s.value(1),key=s.value(2),previous=s.value(3);
        if(previous.empty()){
            Tx tx(*this);
            Statement del(db_,"DELETE FROM settings WHERE scope=? AND subject=? AND key=?");del.text(1,scope);del.text(2,subject);del.text(3,key);
            require(del.step()==SQLITE_DONE,"Rollback failed");audit("config_rollback",subject,std::to_string(revision));tx.commit();
        }else config_set(scope,subject,key,previous,"rollback");
    }
    std::map<std::string,Value> effective(const Bot& b) override{
        std::map<std::string,Value> out;
        // A world/group/bot may change which profile template applies, not
        // merely report a different profile name while using old values.
        std::string active_profile=b.profile;
        std::string active_origin="identity:"+b.id;
        for(const auto& [scope,subject]:std::vector<std::pair<std::string,std::string>>{
                {"world",b.world},{"group",b.group},{"bot",b.id}}){
            Statement s(db_,"SELECT value FROM settings WHERE scope=? AND subject=? AND key='profile'");
            s.text(1,scope);s.text(2,subject);
            if(s.step()==SQLITE_ROW){active_profile=s.value(0);active_origin=scope+":"+subject;}
        }
        auto apply=[&](const std::string& scope,const std::string& subject){
            Statement s(db_,"SELECT key,value FROM settings WHERE scope=? AND subject=? ORDER BY key");s.text(1,scope);s.text(2,subject);
            while(s.step()==SQLITE_ROW){auto key=s.value(0);if(key=="hard_deny"&&scope!="world")continue;
                std::string value=s.value(1);
                if((key=="max_sessions"||key=="max_online")&&scope!="world"){
                    Statement cap(db_,"SELECT value FROM settings WHERE scope='world' AND subject=? AND key=?");
                    cap.text(1,b.world);cap.text(2,key);
                    if(cap.step()==SQLITE_ROW){
                        // SQLite column is TEXT; parse the ceiling explicitly.
                        const std::string ceiling=cap.value(0);
                        if(std::stoll(value)>std::stoll(ceiling)){
                            out[key]={ceiling,"world:"+b.world+"/ceiling"};continue;
                        }
                    }
                }
                out[key]={value,scope+":"+subject};}
        };
        apply("world",b.world);apply("profile",active_profile);apply("group",b.group);apply("bot",b.id);
        out["profile"]={active_profile,active_origin};
        // World hard-deny is the strongest layer; a bot/group cannot turn back
        // on a prohibited action even if that override passes schema validation.
        if(auto it=out.find("hard_deny");it!=out.end()){
            std::string token;
            for(const char c:it->second.value+','){
                if(c==',' || c==';'){
                    if(token=="pvp"||token=="trading"||token=="boss_contest"||token=="party")
                        out[token]={"disabled","world:"+b.world+"/hard_deny"};
                    token.clear();
                }else if(c!=' ')token.push_back(c);
            }
        }
        return out;
    }
    // Side-effect requests are inserted before sending a gameplay command.
    // Duplicate intents are never auto-sent. After reconnect the action must be
    // reconciled with authoritative GameServer state (there is no general
    // idempotency key in the legacy protocol).
    bool start_intent(const std::string& bot,const std::string& intent_id,
                      const std::string& operation,const std::string& before_state){
        require(token(bot)&&token(intent_id)&&token(operation)&&before_state.size()<8192,"Invalid gameplay intent");
        Statement s(db_,"INSERT OR IGNORE INTO intents(bot_id,intent_id,operation,before_state,status,at_ms) VALUES(?,?,?,?,'pending',?)");
        s.text(1,bot);s.text(2,intent_id);s.text(3,operation);s.text(4,before_state);s.integer(5,current_ms());
        require(s.step()==SQLITE_DONE,"Intent insert failed");return sqlite3_changes(db_)==1;
    }
    void intent_status(const std::string& bot,const std::string& intent_id,
                       const std::string& status,const std::string& server_result=""){
        require(status=="indeterminate"||status=="confirmed"||status=="rejected","Invalid intent transition");
        Statement s(db_,"UPDATE intents SET status=?,server_result=? WHERE bot_id=? AND intent_id=? AND status IN ('pending','indeterminate') AND NOT EXISTS (SELECT 1 FROM gameplay_intent_authority a WHERE a.bot_id=intents.bot_id AND a.intent_id=intents.intent_id)");
        s.text(1,status);s.text(2,server_result);s.text(3,bot);s.text(4,intent_id);
        require(s.step()==SQLITE_DONE&&sqlite3_changes(db_)==1,"Intent not pending or already resolved");
    }
    std::vector<std::pair<std::string,std::string>> unresolved_intents(const std::string& bot) override{
        Statement s(db_,"SELECT intent_id,status FROM intents WHERE bot_id=? AND status IN ('pending','indeterminate')");s.text(1,bot);
        std::vector<std::pair<std::string,std::string>> out;
        while(s.step()==SQLITE_ROW)out.emplace_back(s.value(0),s.value(1));return out;
    }
    // Contract thao tác treo (KiemTheMobile#250).
    std::vector<contracts::OpenIntent> open_intents(const std::string& bot) override{
        Statement s(db_,"SELECT i.intent_id,i.operation,i.before_state,i.status,i.server_result,i.at_ms,"
                        "a.world,a.role_id,a.lease_epoch,a.connection_generation FROM intents i "
                        "LEFT JOIN gameplay_intent_authority a ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id "
                        "WHERE i.bot_id=? AND i.status IN ('pending','indeterminate') ORDER BY i.at_ms,i.rowid");
        s.text(1,bot);
        std::vector<contracts::OpenIntent> out;
        int rc;
        while((rc=s.step())==SQLITE_ROW){
            contracts::OpenIntent o;
            o.request={{bot,s.value(6),s.number(7),static_cast<std::uint64_t>(s.number(8)),static_cast<std::uint64_t>(s.number(9))},
                       s.value(1),s.value(0),1,true};
            o.before_state=s.value(2);o.receipt=s.value(4);o.at_ms=s.number(5);
            o.phase=s.value(3)=="pending"?contracts::RequestPhase::pending:contracts::RequestPhase::indeterminate;
            out.push_back(std::move(o));
        }
        require(rc==SQLITE_DONE,"open intents read failed");
        return out;
    }
    contracts::ReleaseOutcome release_intent(const contracts::IntentRelease& r) override{
        using Outcome=contracts::ReleaseOutcome;
        auto text_ok=[](const std::string& v,std::size_t limit){
            return !v.empty()&&v.size()<=limit&&std::none_of(v.begin(),v.end(),[](unsigned char c){return c<32||c==127;});
        };
        if(!text_ok(r.actor,64)||!text_ok(r.note,500))return Outcome::invalid;
        Tx tx(*this);
        Statement held(db_,"SELECT operation,status,at_ms,before_state,server_result FROM intents WHERE bot_id=? AND intent_id=? AND status IN ('pending','indeterminate')");
        held.text(1,r.bot);held.text(2,r.intent_id);
        if(held.step()!=SQLITE_ROW)return Outcome::not_found;
        Statement busy(db_,"SELECT 1 FROM bots b LEFT JOIN leases l ON l.bot_id=b.id WHERE b.id=? AND (b.desired='online' OR l.expires>?)");
        busy.text(1,r.bot);busy.integer(2,current_ms());
        if(busy.step()==SQLITE_ROW)return Outcome::running;
        const auto detail="{\"actor\":"+json(r.actor)+",\"note\":"+json(r.note)+",\"intent\":"+json(r.intent_id)+
            ",\"operation\":"+json(held.value(0))+",\"status\":"+json(held.value(1))+",\"at_ms\":"+std::to_string(held.number(2))+
            ",\"before\":"+json(held.value(3))+",\"receipt\":"+json(held.value(4))+"}";
        Statement update(db_,"UPDATE intents SET status='released' WHERE bot_id=? AND intent_id=? AND status IN ('pending','indeterminate')");
        update.text(1,r.bot);update.text(2,r.intent_id);
        require(update.step()==SQLITE_DONE&&sqlite3_changes(db_)==1,"Intent release failed");
        (void)audit("intent_released",r.bot,detail);
        tx.commit();
        return Outcome::released;
    }
    // Check the lease, persisted role/world and desired state inside the same
    // SQLite write transaction as journal insertion. The worker must check
    // ownership again before socket flush; this is not cross-host fencing.
    bool start_gameplay_intent(const contracts::ProtocolRequest& request,
                               const Lease& lease,const std::string& before_state) override{
        const auto& identity=request.session;
        auto operation_valid=[](std::string_view value){
            if(value.empty()||value.size()>128)return false;
            for(char c:value)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||
                (c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return false;
            return true;
        };
        if(!request.valid()||!request.has_side_effect||!lease.granted||lease.epoch<=0||
           identity.lease_epoch!=static_cast<std::uint64_t>(lease.epoch)||
           !token(identity.bot_id)||!token(identity.world_id)||!token(request.intent_id)||
           !operation_valid(request.capability_id)||before_state.empty()||before_state.size()>=8192||
           identity.connection_generation>static_cast<std::uint64_t>(INT64_MAX))return false;
        Tx tx(*this);
        Statement owned(db_,"SELECT 1 FROM bots b JOIN leases l ON b.id=l.bot_id WHERE b.id=? AND b.world=? AND b.role_id=? AND b.desired='online' AND l.worker=? AND l.epoch=? AND l.expires>?");
        owned.text(1,identity.bot_id);owned.text(2,identity.world_id);owned.integer(3,identity.role_id);
        owned.text(4,lease.worker);owned.integer(5,lease.epoch);owned.integer(6,current_ms());
        if(owned.step()!=SQLITE_ROW)return false;
        Statement unresolved(db_,"SELECT 1 FROM intents WHERE bot_id=? AND status IN ('pending','indeterminate') LIMIT 1");
        unresolved.text(1,identity.bot_id);
        if(unresolved.step()==SQLITE_ROW)return false;
        Statement journal(db_,"INSERT OR IGNORE INTO intents(bot_id,intent_id,operation,before_state,status,at_ms) VALUES(?,?,?,?,'pending',?)");
        journal.text(1,identity.bot_id);journal.text(2,request.intent_id);journal.text(3,request.capability_id);
        journal.text(4,before_state);journal.integer(5,current_ms());
        require(journal.step()==SQLITE_DONE,"Gameplay intent insert failed");
        if(sqlite3_changes(db_)!=1)return false;
        Statement authority(db_,"INSERT INTO gameplay_intent_authority VALUES(?,?,?,?,?,?)");
        authority.text(1,identity.bot_id);authority.text(2,request.intent_id);authority.text(3,identity.world_id);
        authority.integer(4,identity.role_id);authority.integer(5,lease.epoch);
        authority.integer(6,static_cast<std::int64_t>(identity.connection_generation));
        require(authority.step()==SQLITE_DONE,"Gameplay authority insert failed");
        tx.commit();return true;
    }
    // Normal completion cannot use an ACK from an old socket or lease.
    // Cross-generation reconciliation is deliberately separate: only an
    // explicit fresh server-state verdict can close the original journal.
    bool finish_gameplay_intent(const contracts::ProtocolOutcome& outcome,
                                const contracts::SessionIdentity& current,const Lease& lease,
                                const std::string& receipt,bool reconciled=false) override{
        const auto& request=outcome.request;
        if(!request.valid()||!request.has_side_effect||!current.valid()||!lease.granted||
           lease.epoch<=0||current.lease_epoch!=static_cast<std::uint64_t>(lease.epoch)||
           current.bot_id!=request.session.bot_id||current.world_id!=request.session.world_id||
           current.role_id!=request.session.role_id||receipt.size()>=8192||
           request.session.connection_generation>static_cast<std::uint64_t>(INT64_MAX)||
           current.connection_generation>static_cast<std::uint64_t>(INT64_MAX))return false;
        const bool same=contracts::same_authority(request.session,current);
        const bool newer=current.lease_epoch>request.session.lease_epoch||
            (current.lease_epoch==request.session.lease_epoch&&
             current.connection_generation>request.session.connection_generation);
        if(!same&&(!reconciled||!newer))return false;
        std::string phase;
        if(outcome.evidence==contracts::Evidence::client_prediction){
            // Chặng đi đóng theo cách client tin vị trí (protocol.hpp): chỉ b1.move, cùng phiên, confirmed/superseded.
            if(!outcome.predicted_for(current)||reconciled||receipt.empty())return false;
            phase=outcome.phase==contracts::RequestPhase::confirmed?"confirmed":"superseded";
        }else if(outcome.phase==contracts::RequestPhase::indeterminate){
            if(!same||reconciled)return false;
            phase="indeterminate";
        }else{
            if(!outcome.server_observed||!outcome.postcondition_verified||receipt.empty())return false;
            if(outcome.phase==contracts::RequestPhase::confirmed)phase="confirmed";
            else if(outcome.phase==contracts::RequestPhase::rejected)phase="rejected";
            else return false;
        }
        Tx tx(*this);
        Statement owned(db_,"SELECT 1 FROM bots b JOIN leases l ON b.id=l.bot_id WHERE b.id=? AND b.world=? AND b.role_id=? AND l.worker=? AND l.epoch=? AND l.expires>?");
        owned.text(1,current.bot_id);owned.text(2,current.world_id);owned.integer(3,current.role_id);
        owned.text(4,lease.worker);owned.integer(5,lease.epoch);owned.integer(6,current_ms());
        if(owned.step()!=SQLITE_ROW)return false;
        Statement original(db_,"SELECT 1 FROM gameplay_intent_authority a JOIN intents i ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id WHERE a.bot_id=? AND a.intent_id=? AND a.world=? AND a.role_id=? AND a.lease_epoch=? AND a.connection_generation=? AND i.operation=? AND i.status IN ('pending','indeterminate')");
        original.text(1,request.session.bot_id);original.text(2,request.intent_id);
        original.text(3,request.session.world_id);original.integer(4,request.session.role_id);
        original.integer(5,static_cast<std::int64_t>(request.session.lease_epoch));
        original.integer(6,static_cast<std::int64_t>(request.session.connection_generation));
        original.text(7,request.capability_id);
        if(original.step()!=SQLITE_ROW)return false;
        Statement update(db_,"UPDATE intents SET status=?,server_result=? WHERE bot_id=? AND intent_id=? AND status IN ('pending','indeterminate')");
        update.text(1,phase);update.text(2,receipt);update.text(3,current.bot_id);update.text(4,request.intent_id);
        require(update.step()==SQLITE_DONE,"Gameplay intent resolution failed");
        if(sqlite3_changes(db_)!=1)return false;
        tx.commit();return true;
    }
    std::int64_t audit(const std::string& action,const std::string& subject,const std::string& detail) override{
        require(!action.empty()&&action.size()<=64&&!subject.empty()&&subject.size()<=160,"Invalid audit action/subject");
        Statement q(db_,"INSERT INTO audit(at_ms,action,bot_id,detail) VALUES(?,?,?,?)");
        q.integer(1,current_ms());q.text(2,action);q.text(3,subject);q.text(4,detail);
        require(q.step()==SQLITE_DONE,"audit failed");
        return sqlite3_last_insert_rowid(db_);
    }
    std::vector<AuditRow> audits(const std::string& action,const std::string& subject,std::size_t limit) override{
        Statement q(db_,"SELECT id,at_ms,action,bot_id,detail FROM audit WHERE action=? AND (?='' OR bot_id=?) ORDER BY id DESC LIMIT ?");
        q.text(1,action);q.text(2,subject);q.text(3,subject);q.integer(4,static_cast<std::int64_t>(std::min<std::size_t>(limit,INT64_MAX)));
        std::vector<AuditRow> out;
        while(q.step()==SQLITE_ROW)out.push_back(audit_of(q));
        return out;
    }
    std::optional<AuditRow> audit_row(std::int64_t id) override{
        Statement q(db_,"SELECT id,at_ms,action,bot_id,detail FROM audit WHERE id=?");q.integer(1,id);
        if(q.step()!=SQLITE_ROW)return {};
        return audit_of(q);
    }
    std::vector<contracts::SettingRow> settings() override{
        Statement q(db_,"SELECT scope,subject,key,value FROM settings ORDER BY scope,subject,key");
        std::vector<contracts::SettingRow> out;
        while(q.step()==SQLITE_ROW)out.push_back({q.value(0),q.value(1),q.value(2),q.value(3)});
        return out;
    }
    // Contract bản config đang chạy: trạng thái, không ghi audit.
    void put_running_behavior(const contracts::RunningBehavior& r) override{
        require(!r.bot.empty()&&r.bot.size()<=160,"Invalid running behavior bot");
        Statement q(db_,"INSERT INTO behavior_running(bot_id,worker,sha,values_json,applied_ms,checked_ms,file_ok,problems_json) "
                        "VALUES(?,?,?,?,?,?,?,?) ON CONFLICT(bot_id) DO UPDATE SET worker=excluded.worker,sha=excluded.sha,"
                        "values_json=excluded.values_json,applied_ms=excluded.applied_ms,checked_ms=excluded.checked_ms,"
                        "file_ok=excluded.file_ok,problems_json=excluded.problems_json");
        q.text(1,r.bot);q.text(2,r.worker);q.text(3,r.sha);q.text(4,r.values);q.integer(5,r.applied_ms);
        q.integer(6,r.checked_ms);q.integer(7,r.file_ok?1:0);q.text(8,r.problems);
        require(q.step()==SQLITE_DONE,"running behavior write failed");
    }
    std::optional<contracts::RunningBehavior> running_behavior(const std::string& bot) override{
        Statement q(db_,"SELECT bot_id,worker,sha,values_json,applied_ms,checked_ms,file_ok,problems_json FROM behavior_running WHERE bot_id=?");
        q.text(1,bot);
        const int rc=q.step();
        if(rc==SQLITE_DONE)return {};
        require(rc==SQLITE_ROW,"running behavior read failed");
        return contracts::RunningBehavior{q.value(0),q.value(1),q.value(2),q.value(3),q.number(4),q.number(5),q.number(6)!=0,q.value(7)};
    }
    void clear_running_behavior(const std::string& bot,const std::string& worker) override{
        Statement q(db_,"DELETE FROM behavior_running WHERE bot_id=? AND worker=?");q.text(1,bot);q.text(2,worker);
        require(q.step()==SQLITE_DONE,"running behavior clear failed");
    }
    std::int64_t audit_count() override{Statement s(db_,"SELECT COUNT(*) FROM audit");require(s.step()==SQLITE_ROW,"Audit read failed");return s.number(0);}
};
} // namespace ktmbot::persistence
