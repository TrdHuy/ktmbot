#include "../../src/gameplay/combat/hunt_cooldown.hpp"
#include <iostream>
#include <stdexcept>
using ktmbot::gameplay::combat::HuntCooldown;
static unsigned checks=0;
#define CHECK(x) do { ++checks; if(!(x)) throw std::runtime_error(#x); } while(0)
int main(){
    // GameServer KTGlobal.MaxAttackActionDuration 0.8s plus
    // AttackSpeedAdditionDuration 0.1s. Test the conservative action gap.
    constexpr std::uint64_t gap=900;
    HuntCooldown basic;
    CHECK(basic.ready(1,0,0,100));
    basic.sent(100,gap);
    CHECK(!basic.ready(1,0,0,999));
    CHECK(basic.ready(1,0,0,1000)); // no new cooldown packet for normal attack
    basic.sent(1000,gap);
    CHECK(!basic.ready(1,0,0,1899));
    CHECK(basic.ready(1,0,0,1900));
    basic.sent(1900,gap);
    basic.reset(); // reconnect must not remove the previous action guard
    CHECK(!basic.ready(1,0,0,2000));
    CHECK(basic.ready(1,0,0,2800));
    HuntCooldown positive;
    CHECK(!positive.ready(1,100000000000,500,100));
    CHECK(!positive.ready(1,100000000000,500,600)); // SkillCooldown.IsOver: strictly later than the duration
    CHECK(positive.ready(1,100000000000,500,601));
    positive.sent(601,gap);
    CHECK(!positive.ready(1,100000000000,500,1501)); // positive stamp must update
    CHECK(!positive.ready(1,100000000500,500,1501));
    CHECK(!positive.ready(1,100000000500,500,2001));
    CHECK(positive.ready(1,100000000500,500,2002));
    HuntCooldown late;
    CHECK(late.ready(1,0,0,100));
    late.sent(100,gap);
    CHECK(!late.ready(1,100000000001,1500,110));
    CHECK(!late.ready(1,100000000001,1500,1000));
    CHECK(!late.ready(1,100000000001,1500,1610));
    CHECK(late.ready(1,100000000001,1500,1611));
    // KiemTheMobile#286: the stamp of this very cast arrives before its hit is confirmed. It is counted from its
    // own arrival, and confirming the cast must not wait for one more stamp.
    HuntCooldown early;
    CHECK(!early.ready(1,100000000000,500,100000));CHECK(early.ready(1,100000000000,500,100600));
    early.launched();CHECK(!early.updated());
    CHECK(!early.ready(1,100000001000,500,101000));CHECK(early.updated());
    early.sent(101000,300);
    CHECK(!early.waiting()&&early.ready_at()==101501);
    CHECK(!early.ready(1,100000001000,500,101500));
    CHECK(early.ready(1,100000001000,500,101501));
    HuntCooldown denial;
    CHECK(denial.ready(1,0,0,100));
    denial.defer(100,gap);denial.reset();
    CHECK(!denial.ready(1,0,0,999));
    CHECK(denial.ready(1,0,0,1000));
    HuntCooldown invalid;
    CHECK(!invalid.ready(0,0,0,100));
    CHECK(!invalid.ready(1,-1,0,100));
    CHECK(!invalid.ready(1,0,-1,100));
    CHECK(!invalid.ready(1,0,120001,100));
    std::cout<<"hunt-cooldown=PASS checks="<<checks<<"\n";
}
