#include "../src/world_projection.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

static void expect(bool good,const char* msg) {if(!good)throw std::runtime_error(msg);}
static ktmcore::serialization::Bytes raw(std::string_view s) {return {s.begin(),s.end()};}

int main() {
 try {
    using namespace ktmcore::serialization;
    Object init{{1,{std::int64_t{77}}},{5,{std::int64_t{1}}},{9,{std::int64_t{0}}},
      {12,{std::int64_t{6}}},{13,{std::int64_t{7800}}},{14,{std::int64_t{3400}}},
      {16,{std::int64_t{90}}},{18,{std::int64_t{45}}}};
    WorldProjection p(init);
    auto before=p.snapshot();
    expect(before.role==77 && before.level==1 && before.map==6,"initial authoritative snapshot");
    p.observe({141,raw("77:2:150:900")},101);
    auto after=p.snapshot();
    expect(after.level==2 && after.experience==150 && after.level_events==1,"level event via ktmcore World");
    // Protobuf fields: role=77, HP=80, HP max=100. Do not infer other vitals.
    Bytes life;
    expect(append_field(life,{1,std::uint64_t{77}}) && append_field(life,{2,std::uint64_t{80}})
      && append_field(life,{5,std::uint64_t{100}}),"protobuf append");
    p.observe({166,life},110);
    expect(p.snapshot().hp==80 && p.snapshot().vital_events==1,"HP event via ktmcore World");
    p.observe({161,raw("77:8100:3600:3")},111);
    expect(p.snapshot().x==8100 && p.snapshot().y==3600,"position update from authoritative packet");
    p.observe({183,raw("77")},112);
    expect(p.snapshot().hp==0,"death packet zeros health");
    p.observe({999,raw("unknown")},113);
    expect(p.snapshot().unknown==1 && p.snapshot().processed==5,"unknown events counted not fabricated");
    p.observe({23,raw("77")},114);
    expect(p.snapshot().processed==5,"heartbeat must not be interpreted as gameplay");
    WorldProjection new_session(init);
    expect(new_session.snapshot().level==1 && new_session.snapshot().processed==0,
           "reconnect creates a fresh projection from authoritative state");
    std::cout<<"world-projection-test=PASS role=77 level=2 position=8100,3600 death=PASS unknown=1\n";
    return 0;
 } catch (const std::exception& e) {
    std::cerr<<"world-projection-test=FAIL: "<<e.what()<<"\n";
    return 1;
 }
}
