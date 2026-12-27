#pragma once
// Log trace theo từng bot, bật tắt riêng từng bot từ dashboard. Cài đặt nằm trong module observability.
#include <string>
#include <string_view>

namespace ktmbot::contracts {

class BotTracer {
public:
    virtual ~BotTracer() = default;
    [[nodiscard]] virtual bool enabled() const = 0;
    virtual void enable(bool on) = 0;
    // Không bao giờ đưa mật khẩu, khóa hay token vào text.
    virtual void add(std::string_view kind, std::string_view text) = 0;
    virtual void fault(std::string_view reason) = 0;
    virtual void flush() = 0;
};

class TraceBook {
public:
    virtual ~TraceBook() = default;
    [[nodiscard]] virtual BotTracer& bot(const std::string& bot_id) = 0;
    virtual void flush_all() = 0;
};

} // namespace ktmbot::contracts
