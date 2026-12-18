#include "../../src/social/core_adapter.hpp"
#include <ktmcore/protocol/team.hpp>
#include <iostream>
#include <stdexcept>

using namespace ktmbot::social;
using namespace ktmcore::protocol;
using namespace ktmcore::session;

static void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

int main() {
    try {
        World host;
        host.team.load(88,101,{{.id=101,.name="Leader",.map=6,.x=100,.y=200},
                               {.id=102,.name="Bot",.map=6,.x=1,.y=2}},false,102);
        auto live=read_party(host);
        check(live.id==88 && live.leader==101 && live.has(102),"core live party projection");
        auto snapshot=host.team.snapshot();
        check(snapshot.has_value(),"core snapshot");
        auto observed=read_party(*snapshot);
        check(observed.members.size()==2 && observed.members[0].x==100,"core snapshot conversion");

        ktmbot::contracts::SessionIdentity session{"qa-bot","qa-world",102,1,1};
        ktmbot::social::Action leave;
        leave.kind=ActionKind::party_leave;
        leave.request={session,"social.b6","leave-1",10000,true};
        leave.team=88;
        auto encoded=encode_party(leave,host);
        check(encoded.has_value() && encoded->command==50025 && encoded->body.empty(),
              "core team leave frame");
        leave.team=77;
        check(!encode_party(leave,host),"reject stale party before sending leave");

        World invited;
        auto maybe_change=invited.team.text(TeamText::invite,"88:101:Leader",102);
        (void)maybe_change;
        ktmbot::social::Action join;
        join.kind=ActionKind::party_accept;
        join.request={session,"social.b6","join-1",10000,true};
        join.team=88;
        join.target=101;
        join.invite_serial=invited.team.serial();
        auto join_frame=encode_party(join,invited);
        check(join_frame && join_frame->command==50018 &&
              std::string(join_frame->body.begin(),join_frame->body.end())=="-1|88",
              "core team accept frame");
        join.invite_serial++;
        check(!encode_party(join,invited),"reject stale invitation serial");

        std::cout<<"B6 ktmcore adapter tests: PASS (unit only, no live GameServer).\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr<<"B6 core adapter FAIL: "<<ex.what()<<'\n';
        return 1;
    }
}
