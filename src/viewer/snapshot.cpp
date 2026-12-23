#include "snapshot.hpp"

#include <zlib.h>

#include <charconv>
#include <string_view>

namespace ktmbot::viewer::detail {
namespace {
// Loại khóa. Khung server dùng chính command; khung bot gửi cộng thêm kBot.
constexpr int kBot = 100000;
constexpr int kLife = 166, kMotion = 107, kSpeed = 45019, kMonster = 122, kPlayer = 110;
constexpr std::size_t kPrefix = 4096;  // đủ để đọc field đầu của message nén

bool zlib_header(std::span<const std::uint8_t> b) {
    return b.size() > 2 && b[0] == 0x78 && (b[0] * 256 + b[1]) % 31 == 0;
}

std::vector<std::uint8_t> inflate_prefix(std::span<const std::uint8_t> body) {
    std::vector<std::uint8_t> out(kPrefix);
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return {};
    z.next_in = const_cast<Bytef*>(body.data());
    z.avail_in = static_cast<uInt>(body.size());
    z.next_out = out.data();
    z.avail_out = static_cast<uInt>(out.size());
    const int rc = inflate(&z, Z_SYNC_FLUSH);
    out.resize(z.total_out);
    inflateEnd(&z);
    if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) return {};
    return out;
}

bool varint(std::span<const std::uint8_t> data, std::size_t& at, std::uint64_t& value) {
    value = 0;
    for (int shift = 0; shift < 64 && at < data.size(); shift += 7) {
        const auto byte = data[at++];
        value |= std::uint64_t(byte & 0x7f) << shift;
        if (!(byte & 0x80)) return true;
    }
    return false;
}

// "id:map" như 127 (Wire.text(payload).split(":")).
std::optional<std::int64_t> text_id(std::span<const std::uint8_t> body) {
    const std::string_view text(reinterpret_cast<const char*>(body.data()), body.size());
    const auto colon = text.find(':');
    if (colon == std::string_view::npos || text.find(':', colon + 1) != std::string_view::npos) return std::nullopt;
    std::int64_t id = 0, map = 0;
    const auto a = std::from_chars(text.data(), text.data() + colon, id);
    const auto b = std::from_chars(text.data() + colon + 1, text.data() + text.size(), map);
    if (a.ec != std::errc{} || a.ptr != text.data() + colon || b.ec != std::errc{} || b.ptr != text.data() + text.size())
        return std::nullopt;
    return id;
}

// Khóa "mới đè cũ" của khung, hoặc nullopt nếu khung phải giữ nguyên.
std::optional<std::pair<int, std::int64_t>> key_of(Direction direction, int command, std::span<const std::uint8_t> body) {
    if (direction == Direction::bot_to_server) {
        if (command == 112 || command == 613) return std::pair{kBot + command, std::int64_t{0}};
        if (command == 107 || command == 413) return std::pair{kBot + kMotion, std::int64_t{0}};
        return std::nullopt;
    }
    switch (command) {
    case 23:
    case 613:
        return std::pair{command, std::int64_t{0}};
    case 166:  // sprite_life_change_data, field 1 = id
    case 45019:  // g2_c_move_speed_changed, field 1 = id
    case 122:  // monster_data, field 1 = id
        if (auto id = proto_int(body, 1)) return std::pair{command, *id};
        return std::nullopt;
    case 107:  // sprite_notify_other_move_data, field 1 = id
    case 413:  // sprite_stop_move, field 1 = id; cùng khóa với 107: trạng thái chuyển động mới nhất
        if (auto id = proto_int(body, 1)) return std::pair{kMotion, *id};
        return std::nullopt;
    case 110:  // role_data_mini, field 2 = id
        if (auto id = proto_int(body, 2)) return std::pair{kPlayer, *id};
        return std::nullopt;
    default:
        return std::nullopt;
    }
}
} // namespace

std::optional<std::int64_t> proto_int(std::span<const std::uint8_t> body, int field) {
    std::vector<std::uint8_t> inflated;
    if (zlib_header(body)) {
        inflated = inflate_prefix(body);
        body = inflated;
    }
    std::size_t at = 0;
    while (at < body.size()) {
        std::uint64_t tag = 0, value = 0;
        if (!varint(body, at, tag) || tag > 0xffffffffu || (tag >> 3) == 0) return std::nullopt;
        switch (tag & 7) {
        case 0:
            if (!varint(body, at, value)) return std::nullopt;
            if (int(tag >> 3) == field) return static_cast<std::int64_t>(value);
            break;
        case 1:
            at += 8;
            break;
        case 2:
            if (!varint(body, at, value) || value > body.size()) return std::nullopt;
            at += value;
            break;
        case 5:
            at += 4;
            break;
        default:
            return std::nullopt;
        }
        if (int(tag >> 3) == field) return std::nullopt;  // đúng field nhưng không phải số
    }
    return std::nullopt;
}

void Snapshot::clear() {
    role_.reset();
    entry_.reset();
    tail_.clear();
    latest_.clear();
    bytes_ = 0;
}

void Snapshot::begin(Record role) {
    clear();
    bytes_ = role->size();
    role_ = std::move(role);
}

void Snapshot::enter_map(Record entry) {
    tail_.clear();
    latest_.clear();
    bytes_ = (role_ ? role_->size() : 0) + entry->size();
    entry_ = std::move(entry);
}

void Snapshot::drop(Iterator it) {
    bytes_ -= it->record->size();
    if (it->key) {
        auto found = latest_.find(*it->key);
        if (found != latest_.end() && found->second == it) latest_.erase(found);
    }
    tail_.erase(it);
}

bool Snapshot::drop_key(const Key& key) {
    auto found = latest_.find(key);
    if (found == latest_.end()) return false;
    drop(found->second);
    return true;
}

void Snapshot::trim() {
    while (!tail_.empty() && (bytes_ > max_bytes_ || frames() > max_frames_)) drop(tail_.begin());
}

void Snapshot::add(Direction direction, int command, std::span<const std::uint8_t> body, Record record) {
    if (direction == Direction::server_to_bot && command == 127) {
        if (auto id = text_id(body)) {
            for (int kind : {kLife, kMotion, kSpeed}) drop_key({kind, *id});
            const bool monster = drop_key({kMonster, *id});
            const bool player = drop_key({kPlayer, *id});
            if (monster || player) return;  // cả cặp xuất hiện/biến mất rời ảnh chụp
        }
    }
    auto key = key_of(direction, command, body);
    if (key) drop_key(*key);
    bytes_ += record->size();
    tail_.push_back({std::move(record), key});
    if (key) latest_[*key] = std::prev(tail_.end());
    trim();
}

} // namespace ktmbot::viewer::detail
