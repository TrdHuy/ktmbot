#pragma once
// Ảnh chụp của một phiên (#228), không thuộc contract: 104, khung vào map gần nhất và các khung sau đó,
// gộp theo nghĩa để người xem vào giữa chừng không phải phát lại hàng trăm nghìn khung.
//   - Khung "giá trị mới đè cũ" chỉ giữ bản mới nhất theo khóa (máu 166 và di chuyển 107/413/45019 theo
//     id đối tượng, xuất hiện 122/110 theo id, nhịp 23/613 và vị trí 112 bot gửi giữ một bản).
//   - 127 (rời màn hình) xóa xuất hiện 122/110 cùng id và mọi cập nhật của id đó; xóa được thì bỏ luôn 127.
//   - Khung không biết giữ nguyên. Thứ tự tương đối của các khung còn lại không đổi.
//   - Vượt giới hạn byte hoặc số khung thì bỏ khung cũ nhất, trừ 104 và khung vào map.
// Khóa lấy đúng như client ktmcli giải (session.gd ingest, population.gd, layouts.gd).
#include "contract/viewer.hpp"

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ktmbot::viewer::detail {

using Record = std::shared_ptr<const std::vector<std::uint8_t>>;

inline constexpr std::size_t kMaxSnapshotFrames = 20000;

// Số nguyên ở field protobuf `field` (wire varint). Body nén zlib (header 0x78, như Proto.unwrap)
// thì chỉ giải phần đầu đủ để đọc field. Không đọc được thì trả nullopt.
std::optional<std::int64_t> proto_int(std::span<const std::uint8_t> body, int field);

class Snapshot {
public:
    void set_limits(std::size_t max_bytes, std::size_t max_frames) {
        max_bytes_ = max_bytes;
        max_frames_ = max_frames;
    }
    void clear();
    void begin(Record role);
    void enter_map(Record entry);
    // record là bản ghi loopback đã dựng cho khung này; command và body dùng để lấy khóa.
    void add(Direction direction, int command, std::span<const std::uint8_t> body, Record record);

    template <class F> void for_each(F&& f) const {
        if (role_) f(role_);
        if (entry_) f(entry_);
        for (const auto& e : tail_) f(e.record);
    }
    [[nodiscard]] std::size_t bytes() const { return bytes_; }
    [[nodiscard]] std::size_t frames() const { return tail_.size() + (role_ ? 1 : 0) + (entry_ ? 1 : 0); }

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

    Record role_, entry_;
    std::list<Entry> tail_;
    std::map<Key, Iterator> latest_;
    std::size_t bytes_ = 0;
    std::size_t max_bytes_ = 4u << 20, max_frames_ = kMaxSnapshotFrames;
};

} // namespace ktmbot::viewer::detail
