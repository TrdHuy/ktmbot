#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace ktmbot::worker {
namespace movement_policy_detail {
inline std::optional<std::uint64_t> number(std::string_view text) {
    if(text.empty())return {};
    for(char c:text)if(c<'0'||c>'9')return {};
    std::uint64_t value=0;
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    if(result.ec!=std::errc{}||result.ptr!=text.data()+text.size())return {};
    return value;
}
}

// All resource budgets are explicit. These bounds limit a configured policy;
// an absent file leaves the existing movement behavior unchanged.
struct MovementPolicy {
    std::uint32_t max_repaths=0;
    std::uint64_t reload_timeout_ms=0,retry_delay_ms=0;
    bool valid()const {
        return max_repaths>=1&&max_repaths<=16&&reload_timeout_ms>=1000&&
            reload_timeout_ms<=60000&&retry_delay_ms>=1&&retry_delay_ms<=60000;
    }
    bool operator==(const MovementPolicy&)const=default;
    static std::optional<MovementPolicy> parse(std::string_view text) {
        if(text.size()>256)return {};
        std::istringstream in{std::string(text)};
        std::string tag,extra;std::array<std::string,3> fields;
        if(!(in>>tag>>fields[0]>>fields[1]>>fields[2])||tag!="limit"||(in>>extra))return {};
        const auto repaths=movement_policy_detail::number(fields[0]);
        const auto reload=movement_policy_detail::number(fields[1]);
        const auto retry=movement_policy_detail::number(fields[2]);
        if(!repaths||*repaths>UINT32_MAX||!reload||!retry)return {};
        MovementPolicy policy{std::uint32_t(*repaths),*reload,*retry};
        return policy.valid()?std::optional{policy}:std::nullopt;
    }
};

// Explicit QA only: request one ordinary cancellation. Continuing afterward
// requires a separate affirmative field and a durably reconciled cancellation.
struct QaMovementCancelPolicy {
    std::uint64_t delay_ms=0;
    bool continue_after_reconcile=false;
    bool valid()const{return delay_ms>=1&&delay_ms<=60000;}
    bool operator==(const QaMovementCancelPolicy&)const=default;
    static std::optional<QaMovementCancelPolicy> parse(std::string_view text) {
        if(text.size()>128)return {};
        std::istringstream in{std::string(text)};
        std::string tag,delay,continuation,extra;
        if(!(in>>tag>>delay>>continuation)||tag!="once"||(in>>extra)||
           (continuation!="0"&&continuation!="1"))return {};
        const auto value=movement_policy_detail::number(delay);
        if(!value)return {};
        QaMovementCancelPolicy policy{*value,continuation=="1"};
        return policy.valid()?std::optional{policy}:std::nullopt;
    }
};
} // namespace ktmbot::worker
