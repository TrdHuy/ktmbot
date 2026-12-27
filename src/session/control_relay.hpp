#pragma once
// Gói của người điều khiển bot (KiemTheMobile#294; AGENTS.md, mục cùng tên): kiểm gói trước khi gửi, nhớ những gì người để dở
// trên server (162 chưa trả lời, đường đi, giao dịch, gian hàng) để dọn được. Không giữ socket: Connection đưa hàm gửi vào.
#include "../../libs/gametypes/src/contract/control.hpp"
#include "session_monitor.hpp"
#include "wire_helpers.hpp"
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/session/conversion.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <array>
#include <charconv>
#include <functional>
#include <vector>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace ktmbot::session {
class ControlRelay {
public:
    using Code=contracts::ControlCode;
    using Frame=ktmcore::serialization::Frame;
    using Send=std::function<bool(const Frame&)>;
    // Mọi gói phiên đã gửi, của bot lẫn của người.
    void sent(const Frame& f,const ktmcore::serialization::Schema& schema,std::uint64_t now){
        if(f.command==413)walking_=false;
        if(f.command!=123)return;
        const auto row=decode(schema,"scmap_change",f.body,{1});
        if(!row)return;
        if(number(*row,2)<0)forced_.reset();
        transfer_sent_=now?now:1;
    }
    // Mọi gói server gửi về trong game.
    void received(const Frame& f,const ktmcore::session::WorldEvent& event,std::int64_t role){
        if(f.command==162){
            // Tự đọc bằng luật của ktmcore, không dựa vào event.forced: World bỏ qua 162 thứ hai khi 162 đầu chưa có 123 trả về.
            if(const auto to=ktmcore::session::Conversion{}.target(text(f),role,true))
                forced_=ktmcore::serialization::Object{{1,{role}},{2,{std::int64_t(-1)}},{3,{std::int64_t(to->map)}},
                    {4,{std::int64_t(to->x)}},{5,{std::int64_t(to->y)}},{8,{std::int64_t(0)}}};
        }else if(f.command==123){
            transfer_sent_=0;
            if(event.map_reply&&event.map_reply->transfer)*this=ControlRelay{relayed_,controlled_};   // server dọn hết khi đổi map
        }else if(f.command==172){
            // <mã giao dịch>:<role a>:<role b>:<loại>
            const auto n=numbers<4>(text(f));
            if(!n)return;
            const auto [id,a,b,kind]=*n;
            if(kind==3&&(a==role||b==role))trade_=Trade{id,a==role?b:a};
            else if((kind==4||kind==11)&&trade_&&trade_->id==id)trade_.reset();
        }else if(f.command==175){
            // <trạng thái>:<role>:<loại>
            const auto n=numbers<3>(text(f));
            if(!n||(*n)[0]!=0||(*n)[1]!=role)return;
            if((*n)[2]==1)stall_=true;
            else if((*n)[2]==3)stall_=false;
        }
    }
    [[nodiscard]] bool transfer_waiting()const{return forced_.has_value();}
    [[nodiscard]] Code relay(std::span<const std::uint8_t> packet,bool online,std::int64_t role,ktmcore::session::World* world,
                             SessionMonitor* monitor,const ktmcore::serialization::Schema& schema,const Send& send){
        using Rule=contracts::PacketRule;
        if(packet.size()<2||packet.size()>contracts::kMaxControlPacket)return Code::malformed;
        const int command=packet[0]|packet[1]<<8;
        const auto rule=contracts::control_packet_rule(command);
        if(rule==Rule::forbidden)return Code::forbidden;
        if(rule==Rule::session_owned)return Code::none;
        if(!online||!world||!monitor||(forced_&&command!=123))
            return contracts::control_packet_is_automatic(command)?Code::none:Code::changing_map;
        Frame f{command,{packet.begin()+2,packet.end()}};
        std::optional<ktmcore::serialization::Object> row;
        const char* layout=command==107?"sprite_move_data":command==112?"sprite_position_data":
            command==413?"sprite_stop_move":command==123?"scmap_change":nullptr;
        if(layout){
            row=decode(schema,layout,f.body,{1});
            if(!row||number(*row,1)!=role)return Code::malformed;
        }
        // Server đóng kết nối khi TeleportID < 0 mà nó không đang chờ đổi map (KT_TCPHandler_Map.cs).
        if(command==123&&number(*row,2)<0&&!forced_)return Code::forbidden;
        if(!send(f))return Code::too_fast;   // hàng đợi gửi đầy: server đọc không kịp
        relayed_=controlled_=true;
        if(command==107){walking_=true;place(*world,*monitor,number(*row,2),number(*row,3));}
        else if(command==112&&number(*row,2)==world->character.role.number(12))
            place(*world,*monitor,number(*row,3),number(*row,4));
        else if(command==413){
            place(*world,*monitor,number(*row,2),number(*row,3));
            if(const auto to=number(*row,6);to>=0&&to<=7)world->character.role.set(15,to);
        }
        return Code::none;
    }
    // GameConnection::settle_control.
    [[nodiscard]] bool settle(std::uint64_t now,std::uint64_t reply_ms,std::int64_t tick,bool online,std::int64_t role,
                              const ktmcore::session::World* world,const ktmcore::serialization::Schema& schema,const Send& send){
        if(!online||!world)return false;
        if(forced_){
            auto body=ktmcore::serialization::encode_message(schema,"scmap_change",*forced_);
            if(!body||!send({123,std::move(*body)}))return false;   // gửi xong thì sent() xóa forced_
            transfer_sent_=now?now:1;
            return false;
        }
        // 123 đã gửi (của người, hoặc ở trên) mà server chưa trả lời: chờ hết reply_ms. Im luôn thì server đã từ chối.
        if(transfer_sent_&&now<transfer_sent_+reply_ms)return false;
        transfer_sent_=0;
        if(walking_){
            const auto& me=world->character.role;
            auto stop=ktmcore::session::Outgoing{schema,role,true}.stop(me.number(13),me.number(14),me.number(15),tick);
            if(!stop||!send(*stop))return false;
        }
        if(!cancel_deals(role,send))return false;
        controlled_=false;
        return true;
    }
    // Người đã trả bot rồi mà giao dịch họ mời mới được nhận lời, hoặc gian hàng mới mở xong: hủy ngay.
    void sweep(std::int64_t role,const Send& send){if(relayed_&&!controlled_)(void)cancel_deals(role,send);}

    ControlRelay()=default;
private:
    struct Trade{std::int64_t id,other;};
    std::optional<ktmcore::serialization::Object> forced_;   // thân 123 để trả lời 162 cuối
    std::uint64_t transfer_sent_=0;                          // 123 cuối đã gửi mà server chưa trả lời
    std::optional<Trade> trade_;
    bool stall_=false,walking_=false;
    bool relayed_=false,controlled_=false;                   // phiên này từng có gói của người; lượt của người chưa dọn xong
    ControlRelay(bool relayed,bool controlled):relayed_(relayed),controlled_(controlled){}

    bool cancel_deals(std::int64_t role,const Send& send){
        const auto me=std::to_string(role);
        if(trade_){
            const auto body=me+":"+std::to_string(trade_->other)+":4:"+std::to_string(trade_->id);
            if(!send({172,ktmbot::protocol::bytes(body)}))return false;
            trade_.reset();   // server không báo lại cho người vừa hủy
        }
        if(stall_){
            if(!send({175,ktmbot::protocol::bytes(me+":3:0:")}))return false;
            stall_=false;
        }
        return true;
    }
    static void place(ktmcore::session::World& world,SessionMonitor& monitor,std::int64_t x,std::int64_t y){
        if(x<=0||y<=0)return;
        world.character.role.set(13,x);world.character.role.set(14,y);
        monitor.place(x,y);
    }
    static std::string_view text(const Frame& f){return {reinterpret_cast<const char*>(f.body.data()),f.body.size()};}
    static std::optional<ktmcore::serialization::Object> decode(const ktmcore::serialization::Schema& schema,const char* layout,
            std::span<const std::uint8_t> body,std::vector<std::uint32_t> required){
        try{return ktmcore::serialization::decode_message(schema,layout,body,required);}catch(const std::exception&){return {};}
    }
    static std::int64_t number(const ktmcore::serialization::Object& row,int tag){
        for(const auto& [key,value]:row)if(key==tag)if(const auto* n=std::get_if<std::int64_t>(&value.data))return *n;
        return 0;
    }
    template<std::size_t N> static std::optional<std::array<std::int64_t,N>> numbers(std::string_view line){
        std::array<std::int64_t,N> out{};
        for(std::size_t i=0;i<N;++i){
            const auto end=line.find(':');
            if((end==std::string_view::npos)!=(i+1==N))return {};
            const auto part=line.substr(0,end);
            const auto [p,error]=std::from_chars(part.data(),part.data()+part.size(),out[i]);
            if(error!=std::errc{}||p!=part.data()+part.size())return {};
            if(i+1<N)line.remove_prefix(end+1);
        }
        return out;
    }
};
} // namespace ktmbot::session
