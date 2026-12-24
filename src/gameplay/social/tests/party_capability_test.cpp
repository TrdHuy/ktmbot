// make_party: party_mode, party_partner đọc từ config hành vi (tests/behavior_fixture.hpp dựng từ schema và mặc định
// thật); thư mục luật QA qua Ports::rules_dir. off thì không gửi gì; thiếu đối tác, thiếu luật hoặc chưa có config
// thì failed với lý do (lane QA); rules_dir rỗng là chế độ thật (contract B6).
#include "../contract/social.hpp"
#include "behavior_fixture.hpp"
#include "../journal.hpp"
#include <ktmcore/session/batch.hpp>
#include <cctype>
#include <filesystem>
#include <unistd.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

struct World {
    ktmcore::session::Receiver receiver;
    ktmcore::serialization::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;
    std::uint64_t now=1000;
    c::TickResult tick(g::Capability& cap){
        now+=600;
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t>){sent.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return cap.tick(io);
    }
};
static bool has(const g::Capability& cap,const std::string& text){return cap.status().reason.find(text)!=std::string::npos;}

int main(){try{
    namespace fs=std::filesystem;
    const auto dir=fs::temp_directory_path()/("ktmbot-party-"+std::to_string(::getpid()));
    fs::create_directories(dir);
    std::ofstream(dir/"party.txt")<<std::string(64,'a')<<" 5000 1000 64 256 2 100\n6 1 1 1 0 2\n";
    std::ofstream(dir/"chat.txt")<<"xin chao\nchao ban\n";
    {   // Chưa nhận config hành vi: failed với lý do, không gửi gì.
        World w;auto p=g::social::make_party(nullptr,{dir.string()});
        check(w.tick(*p)==c::TickResult::failed&&has(*p,"set_behavior_config")&&w.sent.empty(),"chưa có config thì failed");
    }
    {   // Mặc định party_mode = off: không tổ đội, không gửi gì, không cần thư mục luật.
        World w;auto p=g::social::make_party(nullptr,{});p->set_behavior_config(fixture::behavior());
        check(w.tick(*p)==c::TickResult::idle&&w.tick(*p)==c::TickResult::idle&&w.sent.empty()&&p->status().reason.empty(),
              "party_mode off: idle, không gửi gì");
    }
    {   // lead mà party_partner rỗng: failed nêu khóa thiếu.
        World w;auto p=g::social::make_party(nullptr,{dir.string()});
        p->set_behavior_config(fixture::behavior(R"({"party_mode":"lead"})"));
        check(w.tick(*p)==c::TickResult::failed&&has(*p,"party_partner"),"lead cần party_partner");
    }
    {   // join có đối tác, không có thư mục luật: chế độ thật (B6). Không có GameData thì idle có lý do, không gửi gì.
        World w;auto p=g::social::make_party(nullptr,{});
        p->set_behavior_config(fixture::behavior(R"({"party_mode":"join","party_partner":["BanDong"]})"));
        check(w.tick(*p)==c::TickResult::idle&&has(*p,"GameData")&&w.sent.empty(),"chế độ thật thiếu GameData: idle");
    }
    {   // Luật sai dạng: failed nêu luật tổ đội không hợp lệ.
        const auto bad=dir/"bad";fs::create_directories(bad);std::ofstream(bad/"party.txt")<<"x\n";
        World w;auto p=g::social::make_party(nullptr,{bad.string()});
        p->set_behavior_config(fixture::behavior(R"({"party_mode":"lead","party_partner":["BanDong"]})"));
        check(w.tick(*p)==c::TickResult::failed&&has(*p,"luật tổ đội không hợp lệ"),"luật sai thì failed");
    }
    {   // Đủ config và luật: phiên tổ đội chạy (chưa có World từ server nên chỉ chờ, không failed).
        World w;auto p=g::social::make_party(nullptr,{dir.string()});
        p->set_behavior_config(fixture::behavior(R"({"party_mode":"lead","party_partner":["BanDong"]})"));
        const auto r=w.tick(*p);
        check(r!=c::TickResult::failed&&r!=c::TickResult::idle,"lead đủ config và luật: phiên tổ đội chạy, lý do: "+p->status().reason);
    }
    {   // Mã ý định của tổ đội và gia tộc qua được Store::token (chỉ chữ, số, '_' và '-'; src/persistence/store.hpp):
        // mã có '.' thì nhật ký thật từ chối mọi lần gửi (ca 175 của #101).
        for(const std::string cap:{"b6.party","b6.clan"}){
            World w;std::string id;std::uint64_t seq=0;
            const c::CoreStateView view{w.id,&w.receiver.world,w.now,false};
            const c::WorkerBudget budget{w.id,1,0,4096,1,true,true,true};
            const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){id=r.intent_id;return true;};
            const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
            const c::Send send=[](int,std::span<const std::uint8_t>){return true;};
            c::GameIo io{view,budget,w.receiver,w.schema,w.now,start,finish,send};
            const auto intent=g::social::detail::send_intent(io,cap,seq,15000,50017,"",cap,0,"team=-1");
            bool token=!id.empty()&&id.size()<=64;
            for(char ch:id)token=token&&(std::isalnum(static_cast<unsigned char>(ch))||ch=='_'||ch=='-');
            check(intent&&intent->request.capability_id==cap&&token,"mã ý định "+cap+" hợp lệ với Store::token: "+id);
        }
    }
    fs::remove_all(dir);
    std::cout<<"gameplay-social-party=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-social-party=FAIL "<<e.what()<<"\n";return 1;}}
