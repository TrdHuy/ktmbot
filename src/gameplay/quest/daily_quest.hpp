#pragma once
// Khung chung của hoạt động nhiệm vụ lặp trong ngày (Nghĩa Quân, Hải Tặc): tra nhiệm vụ theo loại trong GameData lúc chạy,
// về NPC, mở hội thoại, nhận, trả, hủy bằng lựa chọn server đưa ra, chờ server xác nhận, giao Hunter, tạm thôi. Không phải
// contract: chỉ army.cpp và pirate.cpp của module dùng; luật riêng của từng loại nằm ở lớp con.
#include "contract/quest.hpp"
#include "observed.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay::quest {
// Số nguyên đứng ngay sau nhãn trong chữ hội thoại; nullopt khi không có nhãn hoặc không có số.
[[nodiscard]] std::optional<int> number_after(const std::string& text,std::string_view label);

class DailyQuest : public Activity {
public:
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        config_=std::move(config);pause_until_=0;   // người vận hành đổi khóa: xét lại ngay
    }
    [[nodiscard]] const std::string& id()const override{return id_;}
    void set_active(bool active)override{active_=active;}
    [[nodiscard]] std::optional<ActivityFocus> focus()const override;
    TickResult tick(GameIo& io)override;
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override;
    void interrupted(const contracts::FinishIntent& finish)override;
    [[nodiscard]] CapabilityStatus status()const override;

protected:
    enum class Want {accept,turnin,cancel,look};   // look: chỉ mở hội thoại để đọc chữ
    enum class Kind {talk,accept,turnin,cancel};
    // Lựa chọn hội thoại cho việc đang muốn làm; refuse khác rỗng là không chọn gì và tạm thôi với lý do đó.
    struct Choice {std::int64_t option=0;std::string refuse;};
    // id: tên hoạt động, tiền tố log và ý định. title: tên tiếng Việt trong lý do.
    DailyQuest(std::string id,std::string title,contracts::QuestKind kind,
               std::shared_ptr<const contracts::GameData> data,Ports ports);

    // ----- Luật riêng của từng loại -----
    [[nodiscard]] virtual std::uint64_t recheck_ms()const=0;
    virtual void read_menu(const ObservedMenu& menu)=0;                     // số lượt, số lần hủy ghi trong chữ
    virtual Choice choose(Want want,const ObservedMenu& menu,const Active* a,const std::string& unfit)=0;
    virtual void confirmed(Kind kind,int task,std::int64_t gain,const std::string& why)=0;   // server đã làm
    virtual TickResult decide(GameIo& io)=0;                                // một nhịp quyết định, không có việc dở
    // Việc dở riêng của loại đó phải làm trước (chế đồ, gói đội); nullopt là không có.
    virtual std::optional<TickResult> own_work(GameIo&){return {};}
    [[nodiscard]] virtual bool own_busy()const{return false;}
    virtual void switched_off(GameIo&){}
    virtual void paused(std::uint64_t){}                                     // vừa tạm thôi
    // Hết reply_ms mà server không làm. Mặc định: bấm NPC, trả thì mở lại hội thoại; nhận, hủy thì tạm thôi.
    virtual TickResult unconfirmed(GameIo& io,Kind kind);
    virtual void dropped(){}                                                // phiên kết thúc

    // ----- Công cụ cho lớp con -----
    [[nodiscard]] std::uint64_t decision_ms()const{return std::uint64_t(config_->integer("decision_ms"));}
    [[nodiscard]] std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    [[nodiscard]] float arrival_tolerance()const{return float(config_->integer("arrival_tolerance"));}
    void block(std::string why);
    void fail(const std::string& why);
    void pause(std::uint64_t now,const std::string& why);
    // Phần điều kiện chung của ready: có config, có nhiệm vụ, không tạm thôi, cấp trong khoảng, đã vào phái.
    [[nodiscard]] bool available(const GameIo& io)const;
    [[nodiscard]] const contracts::QuestDef* quest_of(int id)const;
    // Nhiệm vụ loại này đang làm theo gói server (125/139 hoặc RoleData 26). Server chỉ cho giữ một.
    [[nodiscard]] const Active* current()const;
    void bind(const GameIo& io);   // đọc nhiệm vụ đang giữ của phiên này nếu chưa đọc
    // Cấp nhân vật còn trong khoảng của nhiệm vụ; ngoài khoảng thì server không tính tiến độ (IsTaskValid, ProcessTask.cs:87-97).
    [[nodiscard]] static bool in_level_band(const contracts::QuestDef& q,const GameIo& io){
        const auto level=io.view.server_state->character.role.number(5);
        return level>=q.min_level&&(q.max_level<=0||level<=q.max_level);
    }
    [[nodiscard]] static bool complete(const contracts::QuestDef& q,const Active& a){return q.target_count>0&&a.progress>=q.target_count;}
    [[nodiscard]] std::vector<contracts::NpcSpot> spots(int npc)const;      // chỗ đặt NPC đi được
    TickResult drive_mover(GameIo& io);
    TickResult drive_hunter(GameIo& io);
    TickResult port_result(TickResult r,const CapabilityStatus& status,const char* what);
    // Thôi săn. Hunter còn đòn chờ server hoặc đang đi dở thì làm nốt rồi dừng hẳn.
    void release_hunter();
    // Về NPC (đi qua Mover nếu cần), mở hội thoại, rồi chọn theo want.
    TickResult visit(GameIo& io,const std::vector<int>& npcs,Want want,const Active* a,const std::string& unfit);
    // Đứng cách chỗ đặt NPC chừng này thì bấm được, không đi nữa.
    [[nodiscard]] virtual float talk_range()const{return arrival_tolerance();}
    TickResult visit_acceptor(GameIo& io,Want want){
        return visit(io,{accept_npcs_.begin(),accept_npcs_.end()},want,nullptr,{});
    }

    Ports ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::vector<int> ids_;
    std::set<int> accept_npcs_;
    Observed observed_;
    bool active_=true,failed_=false,moving_=false,hunting_=false;
    unsigned give_ups_=0;   // số lần liền nhau Mover bỏ cuộc trên đường tới NPC
    int told_=0;   // db_id của việc săn đã có một nhịp để Sống sót biết
    std::uint64_t next_=0,pause_until_=0;
    std::string last_reason_;
    bool releasing_=false;   // đã thôi săn, chờ Hunter đóng xong đòn dở

private:
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::talk;
        int task=0,npc=0;
        std::int64_t actor=-1,gain=0;
        std::uint64_t serial=0;
        std::string why;   // lý do hủy
    };
    static const char* label(Kind k);
    std::string intent(const GameIo& io,const char* op);
    std::vector<contracts::NpcSpot> nearest_first(std::vector<contracts::NpcSpot> all,int map,int level)const;
    TickResult send(GameIo& io,Pending p,const std::optional<ktmcore::serialization::Frame>& packet,const std::string& before);

    std::string id_,title_;
    contracts::QuestKind kind_;
    int min_level_=0,max_level_=0;   // max_level_ 0: không giới hạn trên
    std::optional<Pending> pending_;
    std::uint64_t sequence_=0,answered_serial_=0,asked_serial_=0,last_click_ms_=0;
    int unanswered_=0;   // số lần liền nhau server không làm lệnh nhận/hủy

protected:
    [[nodiscard]] bool waiting_server()const{return pending_.has_value();}
    // Lần bấm đang chờ server. give_up: thôi chờ, đóng ngay theo trạng thái server lúc này. Chỉ gọi khi waiting_server.
    TickResult tick_pending(GameIo& io,bool give_up=false);
};

// Ô đi được theo Obs.txt của MapInfo (cùng luật với chính tuyến).
[[nodiscard]] bool walkable(const contracts::MapInfo* m,ktmcore::gameplay::Position p);

template<class... A> void trace(const GameIo& io,std::string_view kind,const A&... parts){
    if(!io.trace||!io.trace->enabled())return;
    std::ostringstream out;(out<<...<<parts);io.trace->add(kind,out.str());
}
} // namespace ktmbot::gameplay::quest
