// Tiêu chí xong của contract di-nhu-client cho Store (libs/gametypes/src/contract/store.hpp, protocol.hpp):
// journal nhận chặng đi đóng theo dự tính như client (Evidence::client_prediction) chỉ khi predicted_for(current),
// cùng phiên, receipt không rỗng; ghi "confirmed" hoặc "superseded" và giải phóng chỗ cho ý định kế.
// Bật bằng -DKTMBOT_CLIENT_MOVE_CRITERIA=ON tới khi persistence cài xong (PR cài đặt bỏ cờ).
#include "../store.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>
namespace db=ktmbot::persistence;
namespace c=ktmbot::contracts;
static unsigned checks=0;
static void req(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
int main(){
    auto path=std::filesystem::temp_directory_path()/("ktmbot-client-prediction-"+std::to_string(getpid())+".sqlite");
    std::filesystem::remove(path);
    try{
        {
            db::Store s(path.string());
            s.register_bot({"bot","qa","group","account","eco"});s.desired("bot","online");
            req(s.update_role("bot",17),"role");
            auto lease=s.acquire("bot","worker",30000);req(lease.granted,"lease");
            const c::SessionIdentity id{"bot","qa",17,std::uint64_t(lease.epoch),3};
            auto request=[&](const std::string& name,const std::string& op="b1.move"){
                return c::ProtocolRequest{id,op,name,999999,true};
            };
            auto predicted=[&](const c::ProtocolRequest& r,c::RequestPhase phase){
                return c::ProtocolOutcome{r,phase,false,true,c::Evidence::client_prediction};
            };
            // Đuổi quái (log nt-cfg): chặng 1 bị thay bằng chặng 2 khi quái chạy, chặng 2 tới nơi.
            const auto first=request("main-1-3-1-move"),second=request("main-1-3-2-move");
            req(s.start_gameplay_intent(first,lease,"map=51;x=8685;y=2800;target-x=8704;target-y=2596"),"chặng 1");
            req(!s.finish_gameplay_intent(predicted(first,c::RequestPhase::superseded),id,lease,"",false),"receipt rỗng: từ chối");
            req(!s.finish_gameplay_intent(predicted(first,c::RequestPhase::superseded),id,lease,
                                          "client-prediction-superseded;x=8695;y=2700",true),"dự tính không dùng để đối chiếu phiên khác");
            req(s.finish_gameplay_intent(predicted(first,c::RequestPhase::superseded),id,lease,
                                         "client-prediction-superseded;x=8695;y=2700",false),"thay đích: superseded");
            req(s.unresolved_intents("bot").empty(),"chặng 1 không còn treo");
            req(s.start_gameplay_intent(second,lease,"map=51;x=8695;y=2700;target-x=8900;target-y=2596"),"chặng 2 nhận ngay, cùng phiên");
            req(s.finish_gameplay_intent(predicted(second,c::RequestPhase::confirmed),id,lease,
                                         "client-prediction-arrival;x=8900;y=2596;speed=12;elapsed-ms=1200;no-161",false),"tới nơi: confirmed");
            req(s.unresolved_intents("bot").empty(),"journal trống sau khi tới nơi");
            // Không phải di chuyển, hoặc sai dạng: từ chối và ý định còn treo.
            const auto hunt=request("main-1-3-3-hunt-cast","b1.hunt");
            req(s.start_gameplay_intent(hunt,lease,"actor=1"),"đòn đánh");
            req(!s.finish_gameplay_intent(predicted(hunt,c::RequestPhase::confirmed),id,lease,"client-prediction-arrival",false),
                "chỉ b1.move được đóng theo dự tính");
            auto server=c::ProtocolOutcome{hunt,c::RequestPhase::superseded,true,true};
            req(!s.finish_gameplay_intent(server,id,lease,"server",false),"superseded không dùng với Evidence::server");
            req(s.unresolved_intents("bot").size()==1,"đòn đánh vẫn chờ kết quả server");
            req(s.finish_gameplay_intent({hunt,c::RequestPhase::confirmed,true,true},id,lease,"server hunt-cast",false),"luật cũ giữ nguyên");
            const auto third=request("main-1-3-4-move");
            req(s.start_gameplay_intent(third,lease,"x=8900"),"chặng 3");
            auto wrong=predicted(third,c::RequestPhase::rejected);
            req(!s.finish_gameplay_intent(wrong,id,lease,"client-prediction",false),"dự tính chỉ có confirmed/superseded");
            auto seen=predicted(third,c::RequestPhase::confirmed);seen.server_observed=true;
            req(!s.finish_gameplay_intent(seen,id,lease,"client-prediction",false),"server_observed thì không phải dự tính");
        }
        for(const auto* suffix:{"","-wal","-shm"})std::filesystem::remove(path.string()+suffix);
        std::cout<<"client-prediction-store=PASS checks="<<checks<<"\n";return 0;
    }catch(const std::exception& e){
        for(const auto* suffix:{"","-wal","-shm"})std::filesystem::remove(path.string()+suffix);
        std::cerr<<"client-prediction-store=FAIL checks="<<checks<<" "<<e.what()<<"\n";return 1;
    }
}
