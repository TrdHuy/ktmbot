#pragma once
// Nhật ký hoạt động của từng bot (contract nhat-ky-bot). Khác trace (trace.hpp):
// - luôn ghi, không có công tắc;
// - không có gói tin;
// - giữ theo số ngày và dung lượng của khóa config hành vi journal_keep_days, journal_max_mb (config/README.md).
// Chỉ worker ghi (src/worker/AGENTS.md, "Nhật ký"). Cài đặt nằm trong module observability
// (src/observability/AGENTS.md). Dashboard đọc file để xem, lọc và tải (scripts/dashboard/README.md, "Nhật ký từng bot").
//
// Một dòng trong file: "<giờ> <loại> <sự kiện> <nội dung>".
// - <giờ> là giờ địa phương ISO-8601 có mili giây và múi giờ, ví dụ 2026-12-24T10:00:00.123+0700;
// - <loại> là journal_kind_name;
// - <sự kiện> khớp [a-z0-9_.-]{1,64};
// - <nội dung> là "khóa=giá trị ..." (giá trị có khoảng trắng đặt trong "...").
// Mật khẩu, token và khóa không bao giờ có trong file: redact_journal_text che theo tên trường, BotJournal::hide che
// theo giá trị.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace ktmbot::contracts {

enum class JournalKind {
    session,   // vòng đời phiên: bắt đầu đăng nhập, vào game, đăng nhập lỗi, ra khỏi game, đổi map (kèm cause, mã);
               // worker ghi thẳng ở các hook kết nối
    decision,  // quyết định của bộ não và module gameplay: mọi dòng log bot ghi (main-*, b*-, ...)
    intent,    // ý định ghi vào nhật ký Store trước khi gửi (start_gameplay_intent)
    result,    // kết quả của ý định (finish_gameplay_intent): confirmed, rejected, indeterminate...
    error,     // lỗi: dòng log có giá trị FAIL/INVALID/FAULT/ERROR/QUARANTINED, ngoại lệ, bộ não ngừng
    config,    // config hành vi áp hoặc bị từ chối (behavior-config=), giới hạn nhật ký đổi
};
inline constexpr std::array kJournalKinds{JournalKind::session, JournalKind::decision, JournalKind::intent,
                                          JournalKind::result, JournalKind::error, JournalKind::config};
[[nodiscard]] constexpr std::string_view journal_kind_name(JournalKind kind) noexcept {
    switch (kind) {
    case JournalKind::session: return "session";
    case JournalKind::decision: return "decision";
    case JournalKind::intent: return "intent";
    case JournalKind::result: return "result";
    case JournalKind::error: return "error";
    case JournalKind::config: return "config";
    }
    return "decision";
}

// Phân loại một dòng log của bot theo tiền tố. Không khớp tiền tố nào thì là decision. Giá trị đầu (sau dấu '=' đầu)
// thuộc kJournalErrorValues thì là error, dù tiền tố là gì.
struct JournalPrefix {
    std::string_view prefix;
    JournalKind kind;
};
inline constexpr std::array kJournalPrefixes{
    JournalPrefix{"async-bot-", JournalKind::session},       // dòng phiên của session: async-bot-online, ...
    JournalPrefix{"bot-control=", JournalKind::session},     // người điều khiển bot (KiemTheMobile#294)
    JournalPrefix{"behavior-config=", JournalKind::config},
    JournalPrefix{"brain-failed=", JournalKind::error},
    JournalPrefix{"worker-fenced=", JournalKind::error},
};
inline constexpr std::array<std::string_view, 6> kJournalErrorValues{"FAIL", "FAILED", "INVALID", "FAULT", "ERROR",
                                                                     "QUARANTINED"};

// Dòng log mà worker đã ghi thẳng vào nhật ký (loại session, src/worker/AGENTS.md "Nhật ký"). Gốc bỏ qua các dòng này
// khi chép stdout vào nhật ký, để mỗi sự kiện chỉ có một dòng.
inline constexpr std::array<std::string_view, 2> kJournalWorkerLines{"bot-session=", "session-ended="};
[[nodiscard]] constexpr bool journal_line_owned_by_worker(std::string_view line) noexcept {
    for (const auto prefix : kJournalWorkerLines)
        if (line.substr(0, prefix.size()) == prefix) return true;
    return false;
}

struct JournalLine {
    JournalKind kind = JournalKind::decision;
    std::string event;  // phần trước '=' đầu nếu khớp [a-z0-9_.-]{1,64}, ngược lại "log"
    std::string text;   // phần sau '=' đầu (khi event lấy từ dòng), ngược lại cả dòng
};
[[nodiscard]] inline JournalLine classify_journal_line(std::string_view line) {
    JournalLine out;
    const auto eq = line.find('=');
    const auto name = eq == line.npos ? std::string_view{} : line.substr(0, eq);
    const bool named = !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
    out.event = named ? std::string(name) : std::string("log");
    out.text = std::string(named ? line.substr(eq + 1) : line);
    for (const auto& p : kJournalPrefixes)
        if (line.substr(0, p.prefix.size()) == p.prefix) { out.kind = p.kind; break; }
    const auto value = std::string_view(out.text).substr(0, std::string_view(out.text).find(' '));
    if (named && std::find(kJournalErrorValues.begin(), kJournalErrorValues.end(), value) != kJournalErrorValues.end())
        out.kind = JournalKind::error;
    return out;
}

// Tên trường không bao giờ ghi giá trị (không phân biệt hoa thường). Tên trường kết thúc bằng "_<tên>" hoặc "-<tên>"
// cũng bị che, ví dụ sdk_token, account-password.
inline constexpr std::array<std::string_view, 9> kJournalSecretFields{"password", "passwd", "pwd",  "pass",  "token",
                                                                      "secret",   "sign",   "otp",  "cookie"};
// Thay giá trị của mọi trường "<tên>=<giá trị>" có tên bị che bằng "***". Giá trị là tới khoảng trắng kế tiếp, hoặc
// cả chuỗi trong "..." nếu bắt đầu bằng dấu ngoặc kép; trong "..." cũng che theo cùng luật. Phần còn lại giữ nguyên.
[[nodiscard]] inline std::string redact_journal_text(std::string_view text) {
    const auto secret = [](std::string_view name) {
        std::string lower(name);
        for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (const auto field : kJournalSecretFields) {
            if (lower == field) return true;
            if (lower.size() > field.size() + 1 && lower.ends_with(field)) {
                const char sep = lower[lower.size() - field.size() - 1];
                if (sep == '_' || sep == '-') return true;
            }
        }
        return false;
    };
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        const auto eq = text.find('=', i);
        if (eq == text.npos) { out.append(text.substr(i)); break; }
        auto start = eq;
        while (start > i && text[start - 1] != ' ') --start;
        out.append(text.substr(i, eq + 1 - i));
        std::size_t end = eq + 1;
        if (end < text.size() && text[end] == '"') {
            const auto close = text.find('"', end + 1);
            end = close == text.npos ? text.size() : close + 1;
        } else {
            end = std::min(text.find(' ', end), text.size());
        }
        const auto value = text.substr(eq + 1, end - eq - 1);
        if (secret(text.substr(start, eq - start))) out.append("***");
        else if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            out.append("\"").append(redact_journal_text(value.substr(1, value.size() - 2))).append("\"");
        else out.append(value);
        i = end;
    }
    return out;
}

// Giới hạn giữ nhật ký của một bot, đọc từ config hành vi của bot đó (journal_keep_days, journal_max_mb * 1 MiB).
// Không có giá trị mặc định ở đây: worker luôn lấy từ BehaviorConfig.
struct JournalLimits {
    std::int64_t keep_days;
    std::int64_t max_bytes;
};

class BotJournal {
public:
    virtual ~BotJournal() = default;
    // Ghi một dòng. event không khớp [a-z0-9_.-]{1,64} thì ghi là "log". Trong text:
    // - ký tự điều khiển đổi thành dấu cách;
    // - cắt ở 4096 byte;
    // - che bằng redact_journal_text và mọi chuỗi đã hide().
    // Dòng error được đẩy xuống đĩa ngay, các loại khác ở flush(). Lỗi đĩa không làm dừng bot (xem observability).
    virtual void record(JournalKind kind, std::string_view event, std::string_view text) = 0;
    // Chuỗi bí mật của bot (mật khẩu tài khoản, token phiên): từ đây mọi lần xuất hiện trong text thành "***".
    // Chuỗi rỗng hoặc ngắn hơn 4 ký tự bị bỏ qua.
    virtual void hide(std::string_view secret) = 0;
    // Áp giới hạn; dọn ngay file quá hạn hoặc vượt dung lượng. Worker gọi trước dòng đầu và mỗi lần config đổi.
    virtual void limits(const JournalLimits& limits) = 0;
    virtual void flush() = 0;
};

class JournalBook {
public:
    virtual ~JournalBook() = default;
    [[nodiscard]] virtual BotJournal& bot(const std::string& bot_id) = 0;
    virtual void flush_all() = 0;
};

} // namespace ktmbot::contracts
