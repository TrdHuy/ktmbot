#include "gameplay/economy/core_commands.hpp"
#include <stdexcept>
#include <iostream>

int main() {
    using namespace ktmbot::gameplay::economy;
    JournalEntry empty{};
    if (dispatchable(empty, Action::shop_buy)) throw std::runtime_error("empty journal was dispatchable");
    if (ascii_packet(0,"invalid")) throw std::runtime_error("invalid opcode accepted");
    const auto packet = ascii_packet(1,"fixture");
    if (!packet || packet->body.size()!=7) throw std::runtime_error("packet wrapper failed");
    std::cout << "b4-core-headers=PASS (compile and pure guard checks, no server execution)\n";
}
