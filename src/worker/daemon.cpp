#include "async_bot.hpp"
#include "contract/worker.hpp"
#include "../persistence/store.hpp"
#include "../observability/trace.hpp"
#include <ktmcore/version.hpp>
#include <curl/curl.h>
#include <openssl/evp.h>
#include <signal.h>
#include <poll.h>
#include <sys/types.h>
#include <unistd.h>
#include <memory>
#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <random>
#include <chrono>
#include <thread>
#include <sstream>
#include <iomanip>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <filesystem>

namespace db=ktmbot::persistence;
namespace worker=ktmbot::worker;
namespace sdk=ktmbot::protocol;
namespace obs=ktmbot::observability;
namespace {
volatile sig_atomic_t alive=1;
void signal_handler(int){alive=0;}
int param(const char* key,int fallback,int min,int max){
    if(!getenv(key))return fallback;
    int v=std::stoi(getenv(key));db::require(v>=min&&v<=max,std::string(key)+" out of range");return v;
}
bool trace_on(const std::map<std::string,db::Value>& policy){
    auto it=policy.find("trace");return it!=policy.end()&&it->second.value=="enabled";
}
struct Managed {
    std::unique_ptr<worker::AsyncBot> client;
    db::Lease lease;
    std::uint64_t started=0,last_status=0;
};
int from_policy(const std::map<std::string,db::Value>& p,const std::string& key,int fallback){
    auto it=p.find(key);if(it==p.end())return fallback;try{return std::stoi(it->second.value);}catch(...){return fallback;}
}
}  // namespace

// Tạm thời (worker/contract): vòng worker cũ, trước đây là main(). Xóa khi worker::run(ports, world) xong.
// data: dữ liệu game gốc đã nạp từ KTM_BOT_GAME_CONFIG; nullptr khi gốc không được cấu hình (khi đó
// không chạy được luồng chính tuyến).
// Bản cũ theo contract, giữ tới khi gốc chuyển sang bản có data (PR gốc xóa cùng lúc).
// Worker không còn đọc file sinh sẵn nên không có data thì chính tuyến từ chối chạy.
int ktmbot::worker::run_daemon(const std::vector<std::string>& args,FrameTap* frames){
    return run_daemon(args,frames,nullptr);
}

int ktmbot::worker::run_daemon(const std::vector<std::string>& args,FrameTap* frames,
                               std::shared_ptr<const contracts::GameData> data){
    const int argc=static_cast<int>(args.size());
    std::vector<const char*> argv_store;for(const auto& a:args)argv_store.push_back(a.c_str());
    const char* const* argv=argv_store.data();
    obs::LogStamp stamp_out(std::cout),stamp_err(std::cerr);
    std::unique_ptr<obs::TraceBook> traces;
    try {
        if(argc<2||argc>3)throw std::runtime_error("usage: ktmbot-worker <botstore.sqlite> [world]");
        const auto world=argc==3?argv[2]:"qa";
        const char* pass=getenv("KTM_BOT_PASSWORD");db::require(pass&&std::strlen(pass)>4,"KTM_BOT_PASSWORD required from secret env");
        const std::string host=getenv("KTM_BOT_HOST")?getenv("KTM_BOT_HOST"):"127.0.0.1";
        const int sdk_port=param("KTM_BOT_SDK_PORT",23870,1,65535);
        const int gs_port=param("KTM_BOT_GS_PORT",23011,1,65535);
        const int capacity=param("KTM_BOT_MAX_SESSIONS",32,1,4096);
        const int auth_limit=param("KTM_BOT_MAX_AUTH",8,1,256);
        const int lease_ttl=param("KTM_BOT_LEASE_TTL_MS",5000,1000,120000);
        const int duration=param("KTM_BOT_RUN_SECONDS",0,0,86400);
        const int min_heartbeat=param("KTM_BOT_MIN_HEARTBEATS",0,0,20);
        const int force_drop=param("KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS",0,0,120);
        const bool observe_gameplay=param("KTM_BOT_OBSERVE_GAMEPLAY",0,0,1)!=0;
        const auto gameplay_catalog=observe_gameplay? sdk::gameplay_reference_catalog():
            std::shared_ptr<const ktmcore::serialization::Schema>{};
        if(observe_gameplay)std::cout<<"gameplay-observation=READ_ONLY reference="<<sdk::gameplay_catalog_reference_sha<<"\n";
        const bool drop_turn_in_receipt=param("KTM_BOT_QA_DROP_TURN_IN_RECEIPT",0,0,1)!=0;
        const bool drop_portal_receipt=param("KTM_BOT_QA_DROP_PORTAL_RECEIPT",0,0,1)!=0;
        std::shared_ptr<const worker::QaMove> qa_move;
        if(const char* move=getenv("KTM_BOT_QA_MOVE_DIR")){
            db::require(observe_gameplay&&host=="127.0.0.1"&&std::string(world)=="qa"&&capacity==1&&force_drop==0,
                "one-shot QA move requires isolated loopback world, observation, one session and no other forced drop");
            qa_move=worker::QaMove::load(move,drop_turn_in_receipt,drop_portal_receipt);
        }
        db::require((!drop_turn_in_receipt&&!drop_portal_receipt)||qa_move,
            "fault test requires isolated QA movement");
        std::shared_ptr<const worker::QuestResources> main_quest;
        if(const char* resources=getenv("KTM_BOT_MAIN_QUEST_DIR")){
            db::require(observe_gameplay&&!qa_move&&host=="127.0.0.1"&&std::string(world)=="qa"&&force_drop==0,
                "experimental mainline dispatch requires isolated QA, verified resources and no fault fixture");
            const char* config=getenv("KTM_BOT_GAME_CONFIG");
            db::require(data&&config&&*config,"main quest requires game data loaded from KTM_BOT_GAME_CONFIG");
            main_quest=worker::QuestResources::load(resources,data,
                std::filesystem::path(config)/"Config"/"KT_Task"/"SystemTasks.xml");
            std::cout<<"main-quest-resources=PASS tasks="<<main_quest->tasks.size()
                     <<" config_sha="<<main_quest->config_sha<<" game_sha="<<data->source_sha()
                     <<" gates="<<main_quest->gates.size()<<" hunts="<<main_quest->hunts.size()<<"\n";
        }
        std::shared_ptr<const worker::PartyResources> party;
        if(const char* resources=getenv("KTM_BOT_PARTY_DIR")){
            db::require(observe_gameplay&&!qa_move&&!main_quest&&host=="127.0.0.1"&&std::string(world)=="qa"&&force_drop==0,
                "experimental social dispatch requires isolated QA and no other gameplay lane");
            party=worker::PartyResources::load(resources);
        }
        const int world_limit=param("KTM_BOT_WORLD_MAX_ONLINE",100000,1,100000);
        signal(SIGINT,signal_handler);signal(SIGTERM,signal_handler);
        curl_global_init(CURL_GLOBAL_DEFAULT);
        db::Store store(argv[1]);
        const char* trace_dir=getenv("KTM_BOT_TRACE_DIR");
        traces=std::make_unique<obs::TraceBook>(obs::BotTraceOptions{
            trace_dir&&*trace_dir?std::string(trace_dir):std::string(argv[1])+".trace",
            std::size_t(param("KTM_BOT_TRACE_LINES",500,0,20000)),
            std::uint64_t(param("KTM_BOT_TRACE_MAX_MB",16,1,4096))*1024*1024});
        std::set<std::string> trace_errors;
        sdk::AsyncSdk auth(auth_limit);
        auto since=db::current_ms();
        std::mt19937_64 engine(std::random_device{}());
        std::string worker_id="wk"+std::to_string(getpid())+std::to_string(engine()&0xffff);
        std::map<std::string,Managed> active;
        std::map<std::string,std::pair<std::uint64_t,std::uint64_t>> totals;
        std::uint64_t last_admin=0,last_lease=0,last_report=0,peak_online=0,acked=0;
        std::cout<<"worker-ready=PASS worker="<<worker_id<<" core-api="<<ktmcore::api_version()
                 <<" max_sessions="<<capacity<<" max_auth="<<auth_limit<<" io_threads=1\n"<<std::flush;
        while(alive && (duration==0 || db::current_ms()-since<duration*1000LL)){
            auto now=static_cast<std::uint64_t>(db::current_ms());
            if(now-last_admin>=400){
                last_admin=now;
                auto bots=store.bots(world);
                std::set<std::string> valid;
                for(const auto& b:bots)if(b.desired=="online")valid.insert(b.id);
                for(auto it=active.begin();it!=active.end();){
                    if(valid.contains(it->first)){++it;continue;}
                    obs::BotScope scope(traces->bot(it->first));
                    totals[it->first]={it->second.client->heartbeats_sent(),it->second.client->heartbeats_ack()};
                    it->second.client->close();store.release(it->first,it->second.lease);store.mark_status(it->first,"offline");
                    std::cout<<"bot-stopped="<<it->first<<"\n";
                    it=active.erase(it);
                }
                for(const auto& b:bots){
                    if(b.desired!="online"||active.contains(b.id)||int(active.size())>=capacity)continue;
                    auto pol=store.effective(b);
                    if(qa_move&&b.role!=0)throw std::runtime_error("QA movement requires an unallocated fresh role");
                    auto max_world=std::min(world_limit,from_policy(pol,"max_online",world_limit));
                    if(max_world<=0)continue;
                    auto lease=store.acquire(b.id,worker_id,lease_ttl,max_world);
                    if(!lease.granted)continue;
                    obs::BotScope scope(traces->bot(b.id));
                    traces->bot(b.id)->enable(trace_on(pol));
                    worker::Settings cfg;
                    cfg.bot_id=b.id;cfg.user=b.account;cfg.password=pass;
                    cfg.host=host;cfg.sdk=sdk_port;cfg.gs=gs_port;cfg.expected_role=b.role;
                    cfg.force_drop_seconds=force_drop;
                    cfg.world_id=b.world;cfg.lease_epoch=static_cast<std::uint64_t>(lease.epoch);
                    cfg.gameplay_catalog=gameplay_catalog;
                    cfg.qa_move=qa_move;
                    cfg.main_quest=main_quest;
                    if(party){
                        auto mode=pol.find("party"),partner=pol.find("party_partner");
                        if(mode!=pol.end()&&mode->second.value!="disabled"&&partner!=pol.end())
                            cfg.party=worker::PartyConfig{party,mode->second.value,partner->second.value};
                    }
                    if(qa_move||main_quest||cfg.party)cfg.qa_lease_valid=[&store,bid=b.id,lease]{
                        auto bot=store.bot(bid);return bot&&bot->desired=="online"&&store.holds(bid,lease);
                    };
                    if(main_quest)cfg.main_policy=[&store,bid=b.id,world=b.world]{
                        auto bot=store.bot(bid);if(!bot)return false;
                        return bot->world==world;
                    };
                    // Which activity to play; survival stays on even when every activity is off.
                    if(main_quest)cfg.activities=[&store,bid=b.id]{
                        std::map<std::string,std::string> values;
                        if(auto bot=store.bot(bid))for(const auto& [key,value]:store.effective(*bot))values[key]=value.value;
                        return ktmbot::contracts::enabled_activities(values);
                    };
                    // Re-read at most once a second so a dashboard change applies at the next decision.
                    cfg.behavior=[&store,bid=b.id,cache=std::make_shared<std::pair<std::uint64_t,ktmbot::contracts::Behavior>>()]{
                        const auto now=std::uint64_t(db::current_ms());
                        if(cache->first&&now-cache->first<1000)return cache->second;
                        if(auto bot=store.bot(bid)){
                            std::map<std::string,std::string> values;
                            for(const auto& [key,value]:store.effective(*bot))values[key]=value.value;
                            cache->second=ktmbot::contracts::Behavior::from(values);
                        }
                        cache->first=now;return cache->second;
                    };
                    if(cfg.party)cfg.party_policy=[&store,bid=b.id,mode=cfg.party->mode,partner=cfg.party->partner]{
                        auto bot=store.bot(bid);if(!bot)return false;
                        auto pol=store.effective(*bot);auto m=pol.find("party"),p=pol.find("party_partner");
                        return m!=pol.end()&&p!=pol.end()&&m->second.value==mode&&p->second.value==partner;
                    };
                    if(qa_move||main_quest||cfg.party){
                        cfg.qa_start_intent=[&store,lease](const auto& request,const auto& before){
                            return store.start_gameplay_intent(request,lease,before);
                        };
                        cfg.qa_finish_intent=[&store,lease](const auto& outcome,const auto& identity,const auto& receipt,bool reconciled){
                            return store.finish_gameplay_intent(outcome,identity,lease,receipt,reconciled);
                        };
                    }
                    cfg.reconnect_budget=from_policy(pol,"reconnect_budget",3);
                    cfg.retry_backoff_ms=from_policy(pol,"retry_backoff_ms",5500);
                    cfg.max_queued_bytes=std::size_t(from_policy(pol,"max_queued_bytes",1048576));
                    auto role_callback=[&store,bid=b.id,lease](std::int64_t role){
                        return store.holds(bid,lease)&&store.update_role(bid,role);
                    };
                    try{
                        Managed managed{std::make_unique<worker::AsyncBot>(std::move(cfg),std::move(role_callback)),lease,now,0};
                        if(frames)managed.client->attach_viewer(frames->open(b.id));
                        active.emplace(b.id,std::move(managed));
                        store.mark_status(b.id,"starting");
                    }catch(...){store.release(b.id,lease);throw;}
                }
            }
            if(now-last_lease>=800){
                last_lease=now;
                for(auto it=active.begin();it!=active.end();){
                    bool still_owns=store.renew(it->first,it->second.lease,lease_ttl);
                    if(!still_owns){
                        obs::BotScope scope(traces->bot(it->first));obs::trace_fault("lease lost");
                        std::cerr<<"worker-fenced="<<it->first<<"\n";
                        it->second.client->close();it=active.erase(it);continue;
                    }
                    ++it;
                }
            }
            auth.poll();
            for(auto& completion:auth.completed()){
                auto it=active.find(completion.bot);
                if(it==active.end())continue;
                obs::BotScope scope(traces->bot(it->first));
                if(!store.holds(it->first,it->second.lease)) {it->second.client->close();continue;}
                try {it->second.client->on_auth(completion);}
                catch(const std::exception& e){it->second.client->suspend(e.what());}
            }
            // Admit bounded asynchronous SDK jobs; no shared event loop waiting on one SDK request.
            for(auto& [id,item]:active){
                obs::BotScope scope(traces->bot(id));
                if(!item.client->pending_auth())item.client->request_auth(auth);
            }
            for(auto& [id,item]:active){
                obs::BotScope scope(traces->bot(id));
                try{item.client->tick();}
                catch(const std::exception& e){item.client->suspend(e.what());}
            }
            std::vector<pollfd> fds;std::vector<worker::AsyncBot*> sockets;
            for(auto& [id,item]:active){
                if(item.client->fd()>=0){fds.push_back({item.client->fd(),item.client->events(),0});sockets.push_back(item.client.get());}
            }
            auto online=std::count_if(active.begin(),active.end(),[](const auto& x){return x.second.client->online();});
            peak_online=std::max(peak_online,static_cast<std::uint64_t>(online));
            if(!fds.empty()){
                int rc=::poll(fds.data(),fds.size(),30);
                if(rc<0&&errno!=EINTR)throw std::runtime_error("socket poll failed");
                for(size_t i=0;i<fds.size();++i){
                    if(fds[i].revents && store.holds(sockets[i]->id(),active.at(sockets[i]->id()).lease)){
                        obs::BotScope scope(traces->bot(sockets[i]->id()));
                        sockets[i]->on_network(fds[i].revents);
                    }
                }
            }else std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if(frames)frames->poll();
            if(qa_move){
                for(const auto& [id,item]:active)if(item.client->qa_move_failed())
                    throw std::runtime_error("QA movement failed; no automatic replay");
            }
            if(main_quest){
                for(const auto& [id,item]:active)if(item.client->main_quest_failed())
                    throw std::runtime_error("mainline QA failed; pending intents preserved");
            }
            if(party){for(const auto& [id,item]:active)if(item.client->party_failed())throw std::runtime_error("social QA failed; no replay");}
            if(now-last_report>=2000){
                last_report=now;
                for(auto& [id,item]:active){
                    if(!store.holds(id,item.lease))continue;
                    if(item.client->quarantined())store.mark_status(id,"quarantined");
                    else if(item.client->online())store.mark_status(id,"online");
                    else if(item.client->recovering())store.mark_status(id,"recovering");
                }
                // The switch is re-read here, so it needs no new login.
                for(const auto& b:store.bots(world))if(active.contains(b.id)){
                    auto* trace=traces->bot(b.id);trace->enable(trace_on(store.effective(b)));
                    if(!trace->failed())trace_errors.erase(b.id);
                    else if(trace_errors.insert(b.id).second)std::cerr<<"bot-trace=FAIL bot="<<b.id<<" reason=cannot write trace files\n";
                }
                traces->flush();
                std::cout<<"worker-heartbeat=OK active="<<active.size()<<" online="<<online
                         <<" pending-auth="<<auth.pending()<<"\n"<<std::flush;
            }
        }
        std::uint64_t frames=0,sent=0,ack=0,reconnects=0;
        for(auto& [id,item]:active){
            obs::BotScope scope(traces->bot(id));
            frames+=item.client->frames();sent+=item.client->heartbeats_sent();ack+=item.client->heartbeats_ack();
            reconnects+=item.client->recoveries();
            totals[id]={item.client->heartbeats_sent(),item.client->heartbeats_ack()};
            std::cout<<"worker-bot="<<id<<" role="<<item.client->role()<<" frames="<<item.client->frames()
                     <<" heartbeat="<<item.client->heartbeats_sent()<<"/"<<item.client->heartbeats_ack()
                     <<" retries="<<item.client->recoveries()<<"\n";
            item.client->close();store.release(id,item.lease);store.mark_status(id,"offline");
        }
        if(min_heartbeat>0 && peak_online>0){
            for(const auto& [id,stats]:totals)
                db::require(stats.second>=static_cast<std::uint64_t>(min_heartbeat),"Missing required heartbeat for bot "+id);
        }
        std::cout<<"worker-summary=PASS peak-online="<<peak_online<<" total-frames="<<frames
                 <<" heartbeats="<<sent<<"/"<<ack<<" recoveries="<<reconnects<<" max_auth="<<auth_limit<<"\n"<<std::flush;
        curl_global_cleanup();return 0;
    }catch(const std::exception& e){
        if(traces)traces->fault_all(std::string("worker stopped: ")+e.what());
        std::cerr<<"worker-summary=FAIL reason="<<e.what()<<"\n";
        curl_global_cleanup();return 1;
    }
}
