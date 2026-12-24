// make_builder: vào phái chưa hỗ trợ (B3) thì nói rõ; phái đọc từ trạng thái server.
#include "../contract/build.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
int main(){try{
    MockMover m;World w;auto b=g::build::make_builder(policy(),std::make_shared<Data>(),{m});
    check(!b->join_faction({3,1,"test"})&&b->status().reason.find("chưa hỗ trợ")!=std::string::npos,"vào phái báo chưa hỗ trợ");
    w.bind(6,1,1,{},5,4);
    check(w.tick(*b)==c::TickResult::idle&&b->faction()==4&&w.sent.empty(),"phái lấy từ server, không gửi gói");
    std::cout<<"gameplay-build=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-build=FAIL "<<e.what()<<"\n";return 1;}}
