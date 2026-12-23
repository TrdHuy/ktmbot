#include "../../src/session/client.hpp"
#include "../../src/session/world_projection.hpp"
#include <memory>
#include <set>
#include <algorithm>
#include <limits>

// A3 vertical slice: one process, one IO event loop, many independent KPlayer
// sockets and state projections. Not the production HA Manager/lease service.
namespace {
struct Options {
    std::string host,user,password;
    int sdk=23870, gs=23011;
    bool initial_register=true;
    int required_heartbeats=0,reconnect_budget=2,force_drop_seconds=0;
};

class BotSession {
    Options cfg_;
    std::unique_ptr<sess::Receiver> receiver_;
    std::unique_ptr<GamePeer> peer_;
    std::unique_ptr<WorldProjection> projection_;
    std::unique_ptr<SessionMonitor> monitor_;
    int role_id_=0;
    std::uint64_t established_ms_=0, retry_after_=0;
    int reconnect_attempts_=0, reconnect_successes_=0;
    bool forced_drop_=false;
    std::uint64_t received_=0, sent_heartbeats_=0, received_heartbeats_=0;
    std::int64_t original_level_=0;
public:
    explicit BotSession(Options config):cfg_(std::move(config)) {}
    [[nodiscard]] const std::string& name() const {return cfg_.user;}
    [[nodiscard]] int role_id() const {return role_id_;}
    [[nodiscard]] bool online() const {return peer_!=nullptr;}
    [[nodiscard]] int fd() const {return peer_?peer_->socket_fd():-1;}
    [[nodiscard]] std::uint64_t retry_after() const {return retry_after_;}
    [[nodiscard]] int reconnect_count() const {return reconnect_successes_;}
    [[nodiscard]] std::uint64_t observed() const {return received_+(monitor_?monitor_->frames_observed():0);}
    [[nodiscard]] std::uint64_t hb_sent() const {return sent_heartbeats_+(monitor_?monitor_->heartbeats_sent():0);}
    [[nodiscard]] std::uint64_t hb_received() const {return received_heartbeats_+(monitor_?monitor_->heartbeats_received():0);}
    [[nodiscard]] WorldProjection::Snapshot snapshot() const {
        return projection_?projection_->snapshot():WorldProjection::Snapshot{};
    }
    void connect() {
        // Do not register twice when recovering; a login attempt may have
        // created the role but lost its acknowledgment, so read roster first.
        auto identity=authenticate("http://"+cfg_.host+":"+std::to_string(cfg_.sdk)+"/",
                                    cfg_.user,cfg_.password,cfg_.initial_register && role_id_==0);
        sess::WorldLogin login;
        auto receiver=std::make_unique<sess::Receiver>();
        auto command=login.authorize(identity,1,20140624,"LinuxFixture66");
        check(bool(command) && command->command==20,"token request failed");
        auto revision=login.revision();
        {
            GamePeer exchange(cfg_.host,cfg_.gs);
            auto response=exchange.request(command->command,text(*command));
            auto step=login.receive(*receiver,revision,20,text(response),ms());
            check(step.packet && step.packet->command==100,"core token exchange invalid");
            command=std::move(step.packet);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        auto play=std::make_unique<GamePeer>(cfg_.host,cfg_.gs);
        auto response=play->request(command->command,text(*command));
        auto step=login.receive(*receiver,revision,100,text(response),ms());
        check(step.packet && step.packet->command==101,"core GS login rejected");
        command=std::move(step.packet);
        auto listing=text(play->request(command->command,text(*command)));
        int id=0;
        std::string role_name="P"+cfg_.user.substr(2);
        check(role_name.size()>=6 && role_name.size()<=12,"bad role name length");
        if (listing.rfind("0:",0)==0) {
            check(cfg_.initial_register && role_id_==0,"expected an existing bot role");
            auto create=sess::create_role(identity.uid+":"+identity.user,0,role_name,1,6);
            const auto answer=text(play->request(102,create));
            check(answer.rfind("1:",0)==0,"role creation rejected: "+answer);
            auto colon=answer.find(':');auto dollar=answer.find('$',colon+1);
            check(colon!=std::string::npos && dollar!=std::string::npos,"role creation id missing");
            id=std::stoi(answer.substr(colon+1,dollar-colon-1));
            std::cout<<"bot="<<cfg_.user<<" role-created="<<id<<"\n";
        }else{
            auto roster=sess::Roster::parse(listing);
            check(!roster.rows().empty(),"bad server roster");
            id=roster.rows().front().id;
        }
        check(id>0 && (role_id_==0 || role_id_==id),"role identity changed across reconnect");
        response=play->request(104,identity.uid+":"+std::to_string(id)+":LinuxFixture66:LinuxHarness");
        auto role=fields(inflate(response.body));
        check(bool(role) && num(*role,1)==id,"role snapshot not authoritative");
        auto name=str(*role,2);
        auto level=num(*role,5);
        auto map=num(*role,12),x=num(*role,13),y=num(*role,14);
        check(name && level && map && x && y && *name==role_name,"role snapshot missing fields");
        check(*level>=1 && (role_id_!=0 || *level==1),"new bot must start level 1");
        auto proj=std::make_unique<WorldProjection>(*role);
        const auto sync=text(play->request(105,std::to_string(id)+":"+std::to_string(dotnet_ticks())));
        check(sync.rfind(std::to_string(id),0)==0,"role time sync invalid");
        const auto result=text(play->request(106,std::to_string(id)));
        check(result==std::to_string(id),"PLAY rejected");
        auto monitor=std::make_unique<SessionMonitor>(*receiver,id,*map,*x,*y,ms(),proj.get());
        play->drain_held([&](const ser::Frame& frame){monitor->observe(frame,ms(),wall_ms());});
        // Do not expose transient peer until every protocol step succeeded.
        if(role_id_==0){role_id_=id;original_level_=*level;}
        else ++reconnect_successes_;
        established_ms_=ms();
        receiver_=std::move(receiver);
        projection_=std::move(proj);
        monitor_=std::move(monitor);
        peer_=std::move(play);
        retry_after_=0;
        std::cout<<"bot="<<cfg_.user<<" login=PASS role="<<id<<" level="<<*level
                 <<" map="<<*map<<" position="<<*x<<","<<*y
                 <<" reconnections="<<reconnect_successes_<<"\n";
    }
    void suspend(std::string reason) {
        if(!peer_)return;
        if(monitor_){
            received_+=monitor_->frames_observed();
            sent_heartbeats_+=monitor_->heartbeats_sent();
            received_heartbeats_+=monitor_->heartbeats_received();
        }
        // Release the old socket before attempting reauthentication. A live
        // GameServer may need a save interval to expire the previous session.
        peer_.reset();monitor_.reset();projection_.reset();receiver_.reset();
        if(reconnect_attempts_ >= cfg_.reconnect_budget)
            throw std::runtime_error("reconnect budget exceeded: "+reason);
        ++reconnect_attempts_;
        retry_after_=ms()+5500;
        std::cout<<"bot="<<cfg_.user<<" transport-lost="<<reason
                 <<" next-attempt="<<reconnect_attempts_<<"\n";
    }
    void retry_if_due() {
        if(peer_ || retry_after_==0 || ms()<retry_after_)return;
        try {connect();}
        catch (const std::exception& e) {
            if(reconnect_attempts_>=cfg_.reconnect_budget)
                throw;
            ++reconnect_attempts_;
            retry_after_=ms()+5500;
            std::cout<<"bot="<<cfg_.user<<" retry-failed="<<e.what()<<"\n";
        }
    }
    void maybe_force_disconnect() {
        if(!peer_||forced_drop_||cfg_.force_drop_seconds<=0)return;
        if(ms()-established_ms_ >= std::uint64_t(cfg_.force_drop_seconds)*1000) {
            forced_drop_=true;
            suspend("qa-forced-drop");
        }
    }
    void tick() {
        if(!peer_)return;
        const auto send=[&](int cmd,std::span<const std::uint8_t> data){
            peer_->send_packet({cmd,ser::Bytes{data.begin(),data.end()}});
            return true;
        };
        try {
            if(!monitor_->tick(ms(),wall_ms(),send))suspend("heartbeat-send-failed");
        }catch(const std::exception& e){suspend(e.what());}
    }
    void incoming() {
        if(!peer_)return;
        try {
            peer_->read_ready([&](const ser::Frame& f){monitor_->observe(f,ms(),wall_ms());});
        } catch (const std::exception& e) {
            const std::string msg=e.what();
            if(msg.find("disconnected")!=std::string::npos || msg.find("TCP read failed")!=std::string::npos)
                suspend(msg);
            else throw; // do not classify malformed packets as recoverable
        }
    }
    void finalize() const {
        check(peer_!=nullptr,"bot offline at end of QA session");
        check(hb_sent() >= std::uint64_t(cfg_.required_heartbeats) &&
              hb_received() >= std::uint64_t(cfg_.required_heartbeats),
              "not enough heartbeat ACKs for bot="+cfg_.user);
        check(role_id_>0 && snapshot().role==role_id_,"role mismatch in projection");
        check(original_level_>=1,"bot never had a valid level");
        if(cfg_.force_drop_seconds>0)check(reconnect_successes_>=1,"forced disconnect did not recover");
    }
};

static int option(const char* name,int fallback,int min,int max) {
    const int v=std::stoi(env(name,std::to_string(fallback).c_str()));
    check(v>=min && v<=max,std::string(name)+" is out of permitted range");
    return v;
}
}

int main() {
    try {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        const int capacity=option("KTM_BOT_MAX_SESSIONS",8,1,1024);
        const int count=option("KTM_BOT_COUNT",1,1,capacity);
        const int seconds=option("KTM_BOT_ONLINE_SECONDS",20,1,600);
        const int minimum=option("KTM_BOT_MIN_HEARTBEATS",0,0,10);
        const int max_retries=option("KTM_BOT_RECONNECT_BUDGET",2,0,6);
        const int force_drop=option("KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS",0,0,120);
        const std::string password=env("KTM_BOT_PASSWORD","");
        check(!password.empty(),"KTM_BOT_PASSWORD is required");
        const std::string host=env("KTM_BOT_HOST","127.0.0.1");
        const int sdk=option("KTM_BOT_SDK_PORT",23870,1,65535);
        const int gs=option("KTM_BOT_GS_PORT",23011,1,65535);
        const bool should_register=env("KTM_BOT_REGISTER","1")=="1";
        std::string base=env("KTM_BOT_USER","");
        if(base.empty()) {
            std::mt19937_64 rng(std::random_device{}());
            std::ostringstream out;out<<"ktqa"<<std::hex<<std::setw(4)<<std::setfill('0')<<(rng()&0xffffUL);
            base=out.str();
        }
        check(base.starts_with("kt"),"KTM_BOT_USER must start with kt");
        check(base.size()>=7 && base.size()<=(count==1?13:10),"bot account prefix length invalid");
        std::vector<std::unique_ptr<BotSession>> bots;
        bots.reserve(count);
        for(int i=0;i<count;++i) {
            auto user=base;
            if(count>1){std::ostringstream out;out<<std::setw(2)<<std::setfill('0')<<i;user+=out.str();}
            auto bot=std::make_unique<BotSession>(Options{host,user,password,sdk,gs,should_register,minimum,max_retries,force_drop});
            bot->connect();
            bots.push_back(std::move(bot));
        }
        std::cout<<"bot-manager-start=PASS sessions="<<count<<" process="<<::getpid()
                 <<" io_threads=1 max-sessions="<<capacity<<"\n";
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
        int max_online=count;
        while(std::chrono::steady_clock::now()<until) {
            for(auto& bot:bots) {
                bot->maybe_force_disconnect();
                bot->retry_if_due();
                bot->tick();
            }
            std::vector<pollfd> sockets;
            std::vector<BotSession*> owners;
            for(auto& bot:bots)if(bot->online()){
                sockets.push_back({bot->fd(),POLLIN,0});owners.push_back(bot.get());
            }
            const int online=int(sockets.size());
            max_online=std::max(max_online,online);
            if(sockets.empty()){
                std::this_thread::sleep_for(std::chrono::milliseconds(150));continue;
            }
            const int ready=::poll(sockets.data(),sockets.size(),150);
            if(ready<0){if(errno==EINTR)continue;throw std::runtime_error("poll failed");}
            if(!ready)continue;
            for(std::size_t i=0;i<sockets.size();++i) {
                auto revents=sockets[i].revents;
                if(!revents)continue;
                if(revents & (POLLHUP|POLLERR|POLLNVAL)){
                    owners[i]->suspend("poll-disconnect");continue;
                }
                if(revents & POLLIN)owners[i]->incoming();
            }
        }
        std::set<int> unique_roles;
        std::uint64_t total_frames=0, total_sent=0,total_received=0;
        int reconnects=0;
        for (const auto& bot:bots) {
            bot->finalize();
            check(unique_roles.insert(bot->role_id()).second,"duplicate role across pooled sessions");
            auto state=bot->snapshot();
            total_frames+=bot->observed();total_sent+=bot->hb_sent();total_received+=bot->hb_received();
            reconnects+=bot->reconnect_count();
            std::cout<<"bot="<<bot->name()<<" final-role="<<bot->role_id()<<" level="<<state.level
                     <<" map="<<state.map<<" hp="<<state.hp<<" projected="<<state.processed
                     <<" unprojected="<<state.unknown<<" frames="<<bot->observed()
                     <<" heartbeat="<<bot->hb_sent()<<"/"<<bot->hb_received()<<"\n";
        }
        std::cout<<"bot-pool=PASS sessions="<<bots.size()<<" unique-roles="<<unique_roles.size()
                 <<" online-max="<<max_online<<" recoveries="<<reconnects
                 <<" observed-frames="<<total_frames<<" heartbeat-sent="<<total_sent
                 <<" heartbeat-acked="<<total_received<<" process="<<::getpid()<<"\n";
        curl_global_cleanup();return 0;
    } catch (const std::exception& e) {
        std::cerr<<"bot-pool=FAIL reason="<<e.what()<<"\n";
        curl_global_cleanup();return 1;
    }
}
