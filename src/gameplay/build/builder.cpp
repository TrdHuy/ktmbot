// make_builder: phát triển nhân vật. Bước này chỉ có phần đọc phái hiện tại; vào phái (B3) chưa cài nên
// join_faction trả false và status().reason nói rõ. Cộng điểm tiềm năng (attribute_session.hpp) đường cũ chỉ
// chạy ở lượt QA cuối (max_completed) nên chưa nối vào bộ não.
#include "contract/build.hpp"
#include <ktmcore/session/world.hpp>

namespace ktmbot::gameplay::build {
namespace {
class FactionBuilder final : public Builder {
    int faction_=0;
    std::string reason_;
public:
    bool join_faction(const FactionGoal&)override{
        reason_="chưa hỗ trợ vào phái (B3 làm sau)";
        return false;
    }
    [[nodiscard]] int faction()const override{return faction_;}
    TickResult tick(GameIo& io)override{
        if(io.view.fresh_for(io.view.session))faction_=int(io.view.server_state->character.role.number(4));
        return TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent&,const GameIo&)override{}
    void interrupted(const contracts::FinishIntent&)override{}
    [[nodiscard]] CapabilityStatus status()const override{return {false,reason_};}
};
} // namespace

std::unique_ptr<Builder> make_builder(const PolicyValues&,std::shared_ptr<const ktmbot::contracts::GameData>,Ports){
    return std::make_unique<FactionBuilder>();
}
} // namespace ktmbot::gameplay::build
