#include "../../src/session/client.hpp"

int main(){
    try{
        curl_global_init(CURL_GLOBAL_DEFAULT);
        const std::string host=env("KTM_BOT_HOST","127.0.0.1");
        const int sdk=std::stoi(env("KTM_BOT_SDK_PORT","23870")), gs=std::stoi(env("KTM_BOT_GS_PORT","23011"));
        const bool new_account=env("KTM_BOT_REGISTER","1")=="1";
        std::string user=env("KTM_BOT_USER","");
        if(user.empty()){
            std::mt19937_64 rng(std::random_device{}());
            std::ostringstream oss;oss<<"kt"<<std::hex<<std::setw(8)<<std::setfill('0')<<(rng()&0xffffffffUL);
            user=oss.str();
        }
        const std::string password=env("KTM_BOT_PASSWORD","");
        check(!password.empty(),"KTM_BOT_PASSWORD is required");
        const std::string roleName="P"+user.substr(2);
        check(roleName.size()>=6 && roleName.size()<=12,"QA bot role name must be 6-12 chars");
        std::cout<<"core-api="<<ktmcore::api_version()<<"\n";
        auto identity=authenticate("http://"+host+":"+std::to_string(sdk)+"/",user,password,new_account);
        sess::WorldLogin login;
        sess::Receiver receiver;
        auto command=login.authorize(identity,1,20140624,"LinuxFixture66");
        check(bool(command) && command->command==20,"ktmcore token request unavailable");
        auto revision=login.revision();
        {
            GamePeer exchange(host,gs);
            auto response=exchange.request(command->command,text(*command));
            auto step=login.receive(receiver,revision,20,text(response),ms());
            check(step.packet && step.packet->command==100,"ktmcore token exchange failed");
            command=std::move(step.packet);
            std::cout<<"gs-token=PASS\n";
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        GamePeer play(host,gs);
        auto response=play.request(command->command,text(*command));
        auto step=login.receive(receiver,revision,100,text(response),ms());
        check(step.packet && step.packet->command==101,"ktmcore game login rejected");
        command=std::move(step.packet);
        std::cout<<"gs-login=PASS\n";
        response=play.request(command->command,text(*command));
        auto listing=text(response);
        int role_id=0;
        if(listing.rfind("0:",0)==0){
            std::cout<<"role-list-empty=PASS\n";
            check(new_account,"existing user has no role; register not requested");
            auto create=sess::create_role(identity.uid+":"+identity.user,0,roleName,1,6);
            auto created=text(play.request(102,create));
            check(created.rfind("1:",0)==0,"role create failed: "+created);
            auto colon=created.find(':');auto dollar=created.find('$',colon+1);
            check(colon!=std::string::npos&&dollar!=std::string::npos,"role ID parse failed");
            role_id=std::stoi(created.substr(colon+1,dollar-colon-1));
            std::cout<<"role-create=PASS role="<<role_id<<"\n";
        }else{
            auto roster=sess::Roster::parse(listing);
            check(!roster.rows().empty(),"role list invalid: "+listing);
            role_id=roster.rows().front().id;
            std::cout<<"role-resume=PASS role="<<role_id<<"\n";
        }
        response=play.request(104,identity.uid+":"+std::to_string(role_id)+":LinuxFixture66:LinuxHarness");
        auto raw=inflate(response.body);
        auto role=fields(raw);
        check(bool(role) && num(*role,1)==role_id,"role data invalid or wrong identity");
        const auto name=str(*role,2);const auto level=num(*role,5);
        const auto map=num(*role,12);const auto x=num(*role,13),y=num(*role,14);
        check(name && level && map && x && y,"missing role snapshot fields");
        check(*name==roleName,"role name mismatch");
        check(*level>=1,"invalid role level");
        if(new_account)check(*level==1,"new bot must start level 1");
        std::cout<<"role-load=PASS level="<<*level<<" map="<<*map<<" position="<<*x<<","<<*y<<"\n";
        auto synced=text(play.request(105,std::to_string(role_id)+":"+std::to_string(dotnet_ticks())));
        check(synced.rfind(std::to_string(role_id),0)==0,"time sync mismatch");
        std::cout<<"time-sync=PASS\n";
        auto played=text(play.request(106,std::to_string(role_id)));
        check(played==std::to_string(role_id),"play ack rejected: "+played);
        std::cout<<"play=PASS\n";
        const int online_seconds=std::stoi(env("KTM_BOT_ONLINE_SECONDS","2"));
        SessionMonitor online(receiver,role_id,*map,*x,*y,ms());
        play.stay_online(online,online_seconds);
        const int required_heartbeats=std::stoi(env("KTM_BOT_MIN_HEARTBEATS","0"));
        check(required_heartbeats>=0 && required_heartbeats<=10,"KTM_BOT_MIN_HEARTBEATS outside 0..10");
        check(online.heartbeats_sent()>=static_cast<std::uint64_t>(required_heartbeats) &&
              online.heartbeats_received()>=static_cast<std::uint64_t>(required_heartbeats),
              "online heartbeat exchange below required threshold");
        std::cout<<"ktmcore-bot-login=PASS role="<<role_id<<" level="<<*level<<" map="<<*map<<"\n";
        curl_global_cleanup();return 0;
    }catch(const std::exception& e){
        std::cerr<<"ktmcore-bot-login=FAIL error="<<e.what()<<"\n";
        curl_global_cleanup();return 1;
    }
}
