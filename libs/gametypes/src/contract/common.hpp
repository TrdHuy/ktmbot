#pragma once
#include <cstdint>
#include <string>

namespace ktmbot::contracts {
// A versioned source-level boundary, not a replacement for ktmcore's protocol/API version.
inline constexpr std::uint16_t kApiMajor = 1;
inline constexpr std::uint16_t kApiMinor = 0;

struct Version {
    std::uint16_t major = kApiMajor;
    std::uint16_t minor = kApiMinor;
};

[[nodiscard]] constexpr bool compatible(Version required, Version provided) noexcept {
    return required.major == provided.major && provided.minor >= required.minor;
}

// An identity is valid only while the worker holds its current lease and socket generation.
struct SessionIdentity {
    std::string bot_id;
    std::string world_id;
    std::int64_t role_id = 0;
    std::uint64_t lease_epoch = 0;
    std::uint64_t connection_generation = 0;

    [[nodiscard]] bool valid() const noexcept {
        return !bot_id.empty() && !world_id.empty() && role_id > 0 &&
               lease_epoch > 0 && connection_generation > 0;
    }
};

[[nodiscard]] inline bool same_authority(const SessionIdentity& lhs,
                                         const SessionIdentity& rhs) noexcept {
    return lhs.valid() && rhs.valid() && lhs.bot_id == rhs.bot_id &&
           lhs.world_id == rhs.world_id && lhs.role_id == rhs.role_id &&
           lhs.lease_epoch == rhs.lease_epoch &&
           lhs.connection_generation == rhs.connection_generation;
}
} // namespace ktmbot::contracts
