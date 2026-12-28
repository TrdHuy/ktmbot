#pragma once
// Ảnh chụp của một phiên (#228), không thuộc contract: 104, khung trạng thái nhân vật của cả phiên (#237),
// khung vào map gần nhất và các khung sau đó, gộp theo nghĩa để người xem vào giữa chừng không phải phát
// lại hàng trăm nghìn khung.
//   - Khung trạng thái (FeedOptions::state_commands) nằm riêng, không xóa khi vào map; cách gộp theo khóa
//     ghi ở AGENTS.md mục "Trạng thái nhân vật cho người xem vào sau"; nhiệm vụ gộp theo từng nhiệm vụ (#242).
//   - Khung "giá trị mới đè cũ" chỉ giữ bản mới nhất theo khóa (máu 166 và di chuyển 107/413/45019 theo
//     id đối tượng, xuất hiện 122/110 theo id, nhịp 23/613 và vị trí 112 bot gửi giữ một bản).
//   - 127 (rời màn hình) xóa xuất hiện 122/110 cùng id và mọi cập nhật của id đó; xóa được thì bỏ luôn 127.
//   - Khung không biết giữ nguyên. Thứ tự tương đối của các khung còn lại không đổi.
//   - Vượt giới hạn byte hoặc số khung thì bỏ khung cũ nhất sau khi vào map, hết rồi mới tới khung trạng
//     thái cũ nhất; không bao giờ bỏ 104 và khung vào map.
// Khóa lấy đúng như client ktmcli giải (session.gd ingest, population.gd, layouts.gd).
#include "contract/viewer.hpp"

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace ktmbot::viewer::detail {

using Record = std::shared_ptr<const std::vector<std::uint8_t>>;

inline constexpr std::size_t kMaxSnapshotFrames = 20000;

// Số nguyên ở field protobuf `field` (wire varint). Body nén zlib (header 0x78, như Proto.unwrap)
// thì chỉ giải phần đầu đủ để đọc field. Không đọc được thì trả nullopt.
std::optional<std::int64_t> proto_int(std::span<const std::uint8_t> body, int field);
// 123 mà server từ chối đổi map (SCMapChange: vào map thì ErrorCode, trường 7, là -1; mã 0 không có trong gói). Không đọc được: coi như vào map.
bool map_refused(std::span<const std::uint8_t> body);

class Snapshot {
public:
    void set_limits(std::size_t max_bytes, std::size_t max_frames) {
        max_bytes_ = max_bytes;
        max_frames_ = max_frames;
    }
    void set_state_commands(std::set<int> commands) { state_commands_ = std::move(commands); }
    // Trạng thái của chính nhân vật thêm cho người điều khiển (#294, FeedOptions::control_state_commands).
    void set_own_commands(std::set<int> commands) { own_commands_ = std::move(commands); }
    void clear();
    void begin(Record role);
    void enter_map(Record entry);
    // Thanh kỹ năng vừa gửi lên server (thân gói 45002): ghi vào trường 30 của 104, vì server không báo lại (KiemTheMobile#336).
    void set_skill_bar(std::span<const std::uint8_t> bar);
    // record là bản ghi loopback đã dựng cho khung này; command và body dùng để lấy khóa.
    void add(Direction direction, int command, std::span<const std::uint8_t> body, Record record);

    template <class F> void for_each(F&& f) const {
        if (role_) f(role_);
        for (const auto& e : state_) f(e.record);
        if (entry_) f(entry_);
        for (const auto& e : tail_) f(e.record);
    }
    [[nodiscard]] std::size_t bytes() const { return bytes_; }
    [[nodiscard]] std::size_t frames() const {
        return tail_.size() + state_.size() + (role_ ? 1 : 0) + (entry_ ? 1 : 0);
    }

private:
    using Key = std::pair<int, std::int64_t>;  // (loại, id)
    struct Entry {
        Record record;
        std::optional<Key> key;
    };
    using Iterator = std::list<Entry>::iterator;

    void drop(Iterator it);
    bool drop_key(const Key& key);
    void trim();
    // Khung trạng thái nhân vật (#237).
    void add_state(int command, std::span<const std::uint8_t> body, Record record);
    bool add_own(int command, std::span<const std::uint8_t> body, Record& record);
    bool add_task(int command, std::span<const std::uint8_t> body, Record& record);
    void drop_state(Iterator it);
    bool drop_state_key(const Key& key);
    void push_state(Record record, std::optional<Key> key);

    Record role_, entry_;
    std::list<Entry> tail_;
    std::map<Key, Iterator> latest_;
    std::set<int> state_commands_, own_commands_;
    std::int64_t own_ = 0;  // role của phiên, trường 1 của 104
    std::list<Entry> state_;
    std::map<Key, Iterator> state_latest_;
    std::map<std::int64_t, std::int64_t> done_tasks_;  // id nhiệm vụ -> db id của lần trả mới nhất trong phiên (#242)
    std::size_t bytes_ = 0;
    std::size_t max_bytes_ = 4u << 20, max_frames_ = kMaxSnapshotFrames;
};

} // namespace ktmbot::viewer::detail
