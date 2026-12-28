#include "snapshot.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <map>
#include <set>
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

// Giải hết body nén; rỗng khi hỏng hoặc dài hơn limit.
std::vector<std::uint8_t> inflate_all(std::span<const std::uint8_t> body, std::size_t limit) {
    std::vector<std::uint8_t> out;
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return {};
    z.next_in = const_cast<Bytef*>(body.data());
    z.avail_in = static_cast<uInt>(body.size());
    int rc = Z_OK;
    while (rc == Z_OK && out.size() < limit) {
        out.resize(std::max<std::size_t>(out.size() * 2, kPrefix));
        z.next_out = out.data() + z.total_out;
        z.avail_out = static_cast<uInt>(out.size() - z.total_out);
        rc = inflate(&z, Z_NO_FLUSH);
    }
    out.resize(z.total_out);
    inflateEnd(&z);
    return rc == Z_STREAM_END ? out : std::vector<std::uint8_t>{};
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

// "a:b" như 127 "id:map" hay 174 "role:id" (Wire.text(payload).split(":")).
std::optional<std::pair<std::int64_t, std::int64_t>> text_pair(std::span<const std::uint8_t> body) {
    const std::string_view text(reinterpret_cast<const char*>(body.data()), body.size());
    const auto colon = text.find(':');
    if (colon == std::string_view::npos || text.find(':', colon + 1) != std::string_view::npos) return std::nullopt;
    std::int64_t first = 0, second = 0;
    const auto a = std::from_chars(text.data(), text.data() + colon, first);
    const auto b = std::from_chars(text.data() + colon + 1, text.data() + text.size(), second);
    if (a.ec != std::errc{} || a.ptr != text.data() + colon || b.ec != std::errc{} || b.ptr != text.data() + text.size())
        return std::nullopt;
    return std::pair{first, second};
}

// Đúng N số nguyên cách nhau bởi ':' như 139 và 163, hoặc nullopt.
template <std::size_t N>
std::optional<std::array<std::int64_t, N>> text_numbers(std::span<const std::uint8_t> body) {
    std::array<std::int64_t, N> out{};
    const char* at = reinterpret_cast<const char*>(body.data());
    const char* const end = at + body.size();
    for (std::size_t i = 0; i < N; ++i) {
        const auto read = std::from_chars(at, end, out[i]);
        if (read.ec != std::errc{}) return std::nullopt;
        at = read.ptr;
        if (i + 1 == N) break;
        if (at == end || *at != ':') return std::nullopt;
        ++at;
    }
    if (at != end) return std::nullopt;
    return out;
}

std::optional<std::int64_t> text_id(std::span<const std::uint8_t> body) {
    if (auto pair = text_pair(body)) return pair->first;
    return std::nullopt;
}

// Mọi field số nguyên ở cấp ngoài của message protobuf (field vắng = 0 như protobuf-net), hoặc nullopt
// nếu không đọc được. Body nén zlib thì giải phần đầu như proto_int.
std::optional<std::map<int, std::int64_t>> proto_fields(std::span<const std::uint8_t> body) {
    std::vector<std::uint8_t> inflated;
    if (zlib_header(body)) {
        inflated = inflate_prefix(body);
        if (inflated.empty()) return std::nullopt;
        body = inflated;
    }
    std::map<int, std::int64_t> out;
    std::size_t at = 0;
    while (at < body.size()) {
        std::uint64_t tag = 0, value = 0;
        if (!varint(body, at, tag) || tag > 0xffffffffu || (tag >> 3) == 0) return std::nullopt;
        switch (tag & 7) {
        case 0:
            if (!varint(body, at, value)) return std::nullopt;
            out[int(tag >> 3)] = static_cast<std::int64_t>(value);
            break;
        case 1: at += 8; break;
        case 2:
            if (!varint(body, at, value) || value > body.size()) return std::nullopt;
            at += value;
            break;
        case 5: at += 4; break;
        default: return std::nullopt;
        }
        if (at > body.size()) return std::nullopt;
    }
    return out;
}

// Khung trạng thái nhân vật (#237): command mang giá trị tuyệt đối của chính bot, giữ bản mới nhất.
bool absolute_state(int command) {
    switch (command) {
    case 138:    // bạc, bạc khóa
    case 170:    // đồng, đồng khóa
    case 141:    // cấp, kinh nghiệm
    case 45000:  // bảng kỹ năng và điểm kỹ năng còn dư
    case 50001:  // chỉ số nhân vật, tiềm năng
    case 50056:  // tinh lực, hoạt lực
    case 50133:  // uy danh, vinh dự
        return true;
    default:
        return false;
    }
}

// Khóa đồ: (loại, id món). ModType của SCModGoods làm món rời túi: vứt, hủy, bán cho NPC.
constexpr int kAddGoods = 130, kModGoods = 131, kMoveGoods = 174, kGoodsInfo = 428, kResetBag = 237;
constexpr int kForge = 163;  // "kết quả:role:món:cấp cường hóa:khóa"
bool goods_leave(std::int64_t mod_type) { return mod_type == 0 || mod_type == 4 || mod_type == 5; }

constexpr int kCooldown = 45011, kCooldownReset = 45024, kBuff = 45015;
// Nhiệm vụ: khóa là (loại, db id). Giá trị 1 của 139 mang nghĩa trả hoặc hủy.
constexpr int kNewTask = 125, kModTask = 139, kAbandonTask = 156;
constexpr std::int64_t kTaskCancelled = -1, kTaskDone = -2;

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

bool map_refused(std::span<const std::uint8_t> body) {
    const auto fields = proto_fields(body);
    if (!fields || !fields->contains(1)) return false;
    const auto code = fields->find(7);
    return code == fields->end() || code->second != -1;
}

void Snapshot::clear() {
    role_.reset();
    entry_.reset();
    tail_.clear();
    latest_.clear();
    state_.clear();
    state_latest_.clear();
    done_tasks_.clear();
    own_ = 0;
    bytes_ = 0;
}

void Snapshot::begin(Record role) {
    clear();
    bytes_ = role->size();
    constexpr std::size_t header = 11;  // [u8 loại][u32 độ dài] rồi [u32 độ dài][u16 command]
    if (role->size() > header) own_ = proto_int(std::span(*role).subspan(header), 1).value_or(0);
    role_ = std::move(role);
}

// Bản ghi 104: [u8 loại][u32 độ dài][u32 độ dài khung][u16 command][body]. Body nén zlib thì giải ra, sửa rồi nén lại.
void Snapshot::set_skill_bar(std::span<const std::uint8_t> bar) {
    constexpr std::size_t header = 11, max_body = 8u << 20, max_bar = 1024;
    constexpr int kBar = 30;  // RoleData.MainQuickBarKeys
    if (!role_ || role_->size() <= header || bar.size() > max_bar) return;
    std::span<const std::uint8_t> body = std::span(*role_).subspan(header);
    const bool packed = zlib_header(body);
    std::vector<std::uint8_t> plain;
    if (packed) {
        plain = inflate_all(body, max_body);
        if (plain.empty()) return;
        body = plain;
    }
    std::vector<std::uint8_t> out;
    out.reserve(body.size() + bar.size() + 8);
    for (std::size_t at = 0; at < body.size();) {
        const auto start = at;
        std::uint64_t tag = 0, value = 0;
        if (!varint(body, at, tag)) return;
        const auto left = [&] { return body.size() - at; };
        switch (tag & 7) {
        case 0: if (!varint(body, at, value)) return; break;
        case 1: if (left() < 8) return; at += 8; break;
        case 2: if (!varint(body, at, value) || value > left()) return; at += value; break;
        case 5: if (left() < 4) return; at += 4; break;
        default: return;  // không hiểu 104 thì giữ nguyên
        }
        if ((tag >> 3) != kBar) out.insert(out.end(), body.begin() + std::ptrdiff_t(start), body.begin() + std::ptrdiff_t(at));
    }
    const auto put = [&](std::uint64_t v) {
        for (; v > 127; v >>= 7) out.push_back(std::uint8_t(v & 127) | 128);
        out.push_back(std::uint8_t(v));
    };
    put(std::uint64_t(kBar) << 3 | 2);
    put(bar.size());
    out.insert(out.end(), bar.begin(), bar.end());
    if (packed) {
        uLongf size = compressBound(static_cast<uLong>(out.size()));
        std::vector<std::uint8_t> small(size);
        if (compress(small.data(), &size, out.data(), static_cast<uLong>(out.size())) != Z_OK) return;
        small.resize(size);
        out = std::move(small);
    }
    auto record = std::make_shared<std::vector<std::uint8_t>>(role_->begin(), role_->begin() + header);
    const auto length = [&](std::size_t at, std::size_t v) {
        for (int i = 0; i < 4; ++i) (*record)[at + std::size_t(i)] = std::uint8_t(v >> (8 * i));
    };
    length(1, out.size() + 6);
    length(5, out.size() + 2);
    record->insert(record->end(), out.begin(), out.end());
    bytes_ += record->size() - role_->size();
    role_ = std::move(record);
    trim();
}

// Khung trạng thái ở lại: chỉ phần sau lần vào map trước bị thay.
void Snapshot::enter_map(Record entry) {
    for (const auto& e : tail_) bytes_ -= e.record->size();
    if (entry_) bytes_ -= entry_->size();
    tail_.clear();
    latest_.clear();
    bytes_ += entry->size();
    entry_ = std::move(entry);
    trim();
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

// Bỏ khung cũ nhất sau khi vào map trước; hết rồi mới tới khung trạng thái cũ nhất.
void Snapshot::trim() {
    while (bytes_ > max_bytes_ || frames() > max_frames_) {
        if (!tail_.empty()) drop(tail_.begin());
        else if (!state_.empty()) drop_state(state_.begin());
        else break;
    }
}

void Snapshot::drop_state(Iterator it) {
    bytes_ -= it->record->size();
    if (it->key) {
        auto found = state_latest_.find(*it->key);
        if (found != state_latest_.end() && found->second == it) state_latest_.erase(found);
    }
    state_.erase(it);
}

bool Snapshot::drop_state_key(const Key& key) {
    auto found = state_latest_.find(key);
    if (found == state_latest_.end()) return false;
    drop_state(found->second);
    return true;
}

void Snapshot::push_state(Record record, std::optional<Key> key) {
    bytes_ += record->size();
    state_.push_back({std::move(record), key});
    if (key) state_latest_[*key] = std::prev(state_.end());
    trim();
}

// Nhiệm vụ cộng dồn: mỗi khung chỉ nói về một nhiệm vụ nên gộp theo db id. Trả về false nếu không đọc được khóa.
bool Snapshot::add_task(int command, std::span<const std::uint8_t> body, Record& record) {
    auto replace = [&](Key key) {
        drop_state_key(key);
        push_state(std::move(record), key);
    };
    // Hủy: nhiệm vụ nhận trong phiên thì rời hẳn; nhiệm vụ có từ 104 thì người xem cần khung hủy.
    auto cancel = [&](std::int64_t db) {
        const bool accepted = drop_state_key({kNewTask, db});
        drop_state_key({kModTask, db});
        if (!accepted) replace({command, db});
    };
    if (command == kModTask) {
        const auto values = text_numbers<5>(body);  // db:nhiệm vụ:giá trị 1:giá trị 2:theo dõi
        if (!values) return false;
        const auto [db, task, value, second, focus] = *values;
        if (value == kTaskCancelled) {
            cancel(db);
            return true;
        }
        // Đã trả: giữ cặp 125 và 139 để client tính lịch sử. Nhiệm vụ lặp lại thì chỉ giữ lần trả mới nhất;
        // khung trả nhiệm vụ của 104 không có 125 nên không bao giờ bị thay.
        if (value == kTaskDone && state_latest_.contains({kNewTask, db})) {
            const auto [old, first] = done_tasks_.try_emplace(task, db);
            if (!first && old->second != db) {
                drop_state_key({kNewTask, old->second});
                drop_state_key({kModTask, old->second});
                old->second = db;
            }
        }
        replace({kModTask, db});
        return true;
    }
    const auto fields = proto_fields(body);  // TaskData: 1 = db id
    if (!fields) return false;
    const auto found = fields->find(1);
    const std::int64_t db = found == fields->end() ? 0 : found->second;
    if (db < 0) return true;  // nhận hoặc hủy thất bại: danh sách nhiệm vụ không đổi
    if (command == kAbandonTask) cancel(db);
    else if (!state_latest_.contains({kNewTask, db})) replace({kNewTask, db});  // client bỏ qua 125 trùng db id
    return true;
}

void Snapshot::add_state(int command, std::span<const std::uint8_t> body, Record record) {
    // Món rời túi: mọi khung của món đó đi theo; món nhặt trong phiên thì cả khung rời túi cũng bỏ.
    auto leave = [&](std::int64_t id, Key key) {
        const bool added = drop_state_key({kAddGoods, id});
        for (int kind : {kModGoods, kMoveGoods, kGoodsInfo, kForge}) drop_state_key({kind, id});
        if (!added) push_state(std::move(record), key);
    };
    auto keyed = [&](Key key) {
        drop_state_key(key);
        push_state(std::move(record), key);
    };
    if (absolute_state(command)) return keyed({command, 0});
    if (command == kResetBag) {
        for (int kind : {kAddGoods, kModGoods, kMoveGoods, kGoodsInfo, kForge, kResetBag}) {
            auto it = state_latest_.lower_bound({kind, std::numeric_limits<std::int64_t>::min()});
            while (it != state_latest_.end() && it->first.first == kind) {
                auto entry = it->second;
                ++it;
                drop_state(entry);
            }
        }
        return push_state(std::move(record), Key{kResetBag, 0});
    }
    if ((command == kNewTask || command == kModTask || command == kAbandonTask) && add_task(command, body, record)) return;
    if (command == kForge) {
        if (const auto values = text_numbers<5>(body)) return keyed({kForge, (*values)[2]});
    }
    if (command == kMoveGoods) {
        if (auto pair = text_pair(body)) return leave(pair->second, {kMoveGoods, pair->second});
        return push_state(std::move(record), std::nullopt);
    }
    if (command == kAddGoods || command == kModGoods || command == kGoodsInfo || command == 50003 || command == 50069) {
        if (auto fields = proto_fields(body)) {
            auto field = [&](int f) { auto it = fields->find(f); return it == fields->end() ? std::int64_t{0} : it->second; };
            switch (command) {
            case kAddGoods: return keyed({kAddGoods, field(2)});     // add_goods_data: 2 = id món
            case kGoodsInfo: return keyed({kGoodsInfo, field(1)});   // GoodsData: 1 = id món
            case kModGoods:                                          // SCModGoods: 2 = ModType, 3 = id món
                if (goods_leave(field(2))) return leave(field(3), {kModGoods, field(3)});
                return keyed({kModGoods, field(3)});
            default: return keyed({command, field(1)});              // 50003: role, 50069: loại danh vọng
            }
        }
    }
    // Không đọc được khóa, hoặc command thêm qua cấu hình: giữ nguyên.
    push_state(std::move(record), std::nullopt);
}

// Hồi chiêu, hiệu ứng, chế độ và trị PK, ngựa của chính nhân vật (#294): server không gửi lại khi vào map khác. false: khung của
// người khác hoặc không đọc được, xử lý như khung thường.
bool Snapshot::add_own(int command, std::span<const std::uint8_t> body, Record& record) {
    auto keyed = [&](Key key) {
        drop_state_key(key);
        push_state(std::move(record), key);
        return true;
    };
    const std::string_view text(reinterpret_cast<const char*>(body.data()), body.size());
    if (command == kCooldownReset) {  // các mã kỹ năng được giữ lại, cách nhau bởi ':'
        std::set<std::int64_t> keep;
        for (std::size_t at = 0; at <= text.size();) {
            const auto end = std::min(text.find(':', at), text.size());
            std::int64_t id = 0;
            const auto read = std::from_chars(text.data() + at, text.data() + end, id);
            if (read.ec == std::errc{} && read.ptr == text.data() + end) keep.insert(id);
            at = end + 1;
        }
        for (auto it = state_latest_.lower_bound({kCooldown, std::numeric_limits<std::int64_t>::min()});
             it != state_latest_.end() && it->first.first == kCooldown;) {
            const auto entry = it++;
            if (!keep.contains(entry->first.second)) drop_state(entry->second);
        }
        return keyed({kCooldownReset, 0});  // giữ khung này: nó còn xóa hồi chiêu có sẵn trong 104
    }
    if (command == kCooldown || command == kBuff) {
        const auto fields = proto_fields(body);
        if (!fields) return false;
        auto field = [&](int f) { auto it = fields->find(f); return it == fields->end() ? std::int64_t{0} : it->second; };
        if (command == kCooldown) return keyed({kCooldown, field(1)});
        // G2C_SpriteBuff: 1 = role, 2 = kỹ năng, 7 = 1 thêm, 0 xóa. Bản xóa cũng giữ, vì hiệu ứng có thể có sẵn trong 104.
        if (own_ == 0 || field(1) != own_) return false;
        return keyed({kBuff, field(2)});
    }
    // 151 "role:chế độ:phe", 152 "role:trị", 50046 "role:trạng thái".
    std::int64_t id = 0;
    const auto read = std::from_chars(text.data(), text.data() + text.size(), id);
    if (read.ec != std::errc{} || read.ptr == text.data() + text.size() || *read.ptr != ':' || own_ == 0 || id != own_) return false;
    return keyed({command, 0});
}

void Snapshot::add(Direction direction, int command, std::span<const std::uint8_t> body, Record record) {
    if (direction == Direction::server_to_bot && state_commands_.contains(command))
        return add_state(command, body, std::move(record));
    if (direction == Direction::server_to_bot && own_commands_.contains(command) && add_own(command, body, record)) return;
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
