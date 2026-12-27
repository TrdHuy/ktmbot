// Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294) cho session: relay, transfer_waiting, settle_control
// (connection.hpp). Kết nối thật, SDK và server game giả.
#include "fake_game_server.hpp"
#include <functional>

namespace {
using Code=contracts::ControlCode;
using I=std::int64_t;

struct Session {
    int sdk_port=0,game_port=0,sdk,game,peer=-1;
    std::atomic<bool> stop{false};
    std::thread sdk_thread;
    std::unique_ptr<contracts::ConnectionPool> pool=session::make_connection_pool(1);
    std::unique_ptr<contracts::GameConnection> connection;
    std::vector<ser::Frame> sent;std::size_t answered=0;
    Session(){
        sdk=listen_local(sdk_port);game=listen_local(game_port);
        sdk_thread=std::thread(serve_sdk,sdk,std::ref(stop));
        contracts::ConnectionConfig cfg;
        cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";cfg.password="s"+std::to_string(now_ms());
        cfg.sdk_port=sdk_port;cfg.game_port=game_port;cfg.expected_role=5;cfg.lease_epoch=1;
        cfg.owns_lease=[]{return true;};cfg.observe_gameplay=true;cfg.gameplay=true;
        connection=pool->open(cfg);
        connection->set_hooks({.on_sent=[this](int cmd,std::span<const std::uint8_t> b){sent.push_back({cmd,{b.begin(),b.end()}});}});
    }
    ~Session(){connection->close();if(peer>=0)::close(peer);stop=true;sdk_thread.join();::close(sdk);::close(game);}
    bool until(const std::function<bool()>& done,int limit_ms=8000){
        for(const auto end=now_ms()+std::uint64_t(limit_ms);now_ms()<end;){
            pool->wait(5);
            connection->poll(now_ms(),[](const auto&,const auto&){});
            if(readable(game,0)){if(peer>=0)::close(peer);peer=::accept(game,nullptr,nullptr);}
            for(;answered<sent.size()&&peer>=0;++answered)switch(sent[answered].command){
                case 20: reply(20,text(uid+":acc:ticket:1"));break;
                case 100:reply(100,text("42:extra"));break;
                case 101:reply(101,text("1:5$0$2$Pt001$12$5$1_2_3_4_5"));break;
                case 104:reply(104,role_data());break;
                case 105:reply(105,text("5:1:2"));break;
                case 106:reply(106,text("5"));break;
                default:break;
            }
            if(done())return true;
        }
        return false;
    }
    void reply(int cmd,const ser::Bytes& b){send_all(peer,server_frame(cmd,b));}
    ser::Bytes body(const char* layout,ser::Object fields){
        auto b=ser::encode_message(connection->schema(),layout,fields);
        if(!b)std::abort();
        return *b;
    }
    Code relay(int cmd,const ser::Bytes& b){
        ser::Bytes packet{std::uint8_t(cmd),std::uint8_t(cmd>>8)};packet.insert(packet.end(),b.begin(),b.end());
        return connection->relay(packet);
    }
    [[nodiscard]] long count(int cmd)const{return std::count_if(sent.begin(),sent.end(),[&](const auto& f){return f.command==cmd;});}
    [[nodiscard]] I at(int tag){return connection->receiver().world.character.role.number(tag);}
    ser::Bytes walk(I role,I x,I y){return body("sprite_move_data",{{1,{role}},{2,{x}},{3,{y}},{4,{x+200}},{5,{y}},{6,{std::string{}}}});}
    ser::Bytes transfer(I role,I teleport){return body("scmap_change",{{1,{role}},{2,{teleport}},{3,{I(39)}},{4,{I(1000)}},{5,{I(2000)}}});}
};
} // namespace

int main(){
    Session s;
    if(!s.until([&]{return s.connection->phase()==contracts::ConnectionPhase::online;})){
        std::cerr<<"FAIL vào game: "<<s.connection->metrics().error<<"\n";return 1;}
    // Gửi nguyên body, và World đi theo người vì server không gửi lại chuyển động của chính nhân vật.
    const auto move=s.walk(5,4260,4310);
    expect(s.relay(107,move)==Code::none&&s.count(107)==1&&s.sent.back().body==move,"107 gửi nguyên body");
    expect(s.at(13)==4260&&s.at(14)==4310,"vị trí theo điểm đầu của 107");
    expect(s.relay(112,s.body("sprite_position_data",{{1,{I(5)}},{2,{I(38)}},{3,{I(4300)}},{4,{I(4310)}}}))==Code::none&&s.at(13)==4300,
           "vị trí theo 112");
    expect(s.relay(413,s.body("sprite_stop_move",{{1,{I(5)}},{2,{I(4320)}},{3,{I(4311)}},{4,{I(1)}},{5,{I(12)}},{6,{I(3)}}}))==Code::none&&
           s.at(13)==4320&&s.at(14)==4311&&s.at(15)==3,"vị trí và hướng theo 413");
    expect(s.relay(61234,text("lệnh lạ"))==Code::none&&s.count(61234)==1,"lệnh không nằm trong danh sách chặn thì được gửi");
    // Thanh kỹ năng (45002): server không trả lời, World nhớ thanh người vừa đặt để bot không xếp đè (KiemTheMobile#336).
    const std::string bar="-1|194|-1|-1|-1|-1|-1|-1|-1|-1";
    expect(s.relay(45002,text(bar))==Code::none&&s.count(45002)==1&&s.connection->receiver().world.character.role.text(30)==bar,"thanh kỹ năng người vừa đặt");
    // Session tự lo: bỏ im lặng. Bị chặn hoặc hỏng: không gửi, phiên vẫn sống.
    const auto quiet=s.sent.size();
    for(int own:{23,105,106,124})expect(s.relay(own,text("5"))==Code::none,"gói session tự gửi thì bỏ im lặng");
    for(int bad:{20,22,100,102,104,1141,14000,50200,0xffff})expect(s.relay(bad,text("5"))==Code::forbidden,"đăng nhập, chọn role, thoát: chặn");
    expect(s.connection->relay(ser::Bytes{107})==Code::malformed&&s.connection->relay({})==Code::malformed,"gói cụt");
    expect(s.connection->relay(ser::Bytes(contracts::kMaxControlPacket+1,1))==Code::malformed,"gói quá dài");
    expect(s.relay(107,s.walk(6,1,1))==Code::malformed&&s.at(13)==4320,"role khác");
    expect(s.relay(107,text("\xff\xff\xff"))==Code::malformed,"body không giải mã được");
    expect(s.relay(123,s.transfer(5,-1))==Code::forbidden,"123 trực tiếp khi server không chuyển map: server sẽ đóng kết nối");
    expect(s.sent.size()==quiet,"không gửi gói nào ở trên");
    // Server đòi chuyển map (162): chờ 123 của người, các gói khác bị giữ lại.
    s.reply(162,text("5:39:1000:2000:1:0"));   // ClientManager.NotifyChangeMap: role:map:x:y:hướng:0
    expect(s.until([&]{return s.connection->transfer_waiting();},2000),"nhớ gói 162 chưa trả lời");
    expect(s.relay(107,move)==Code::changing_map&&s.relay(112,text("x"))==Code::none&&s.sent.size()==quiet,"đang chuyển map");
    expect(s.relay(123,s.transfer(5,-1))==Code::none&&s.count(123)==1&&!s.connection->transfer_waiting(),"người trả lời 162");
    // Trả lại: đang đi thì dừng; 162 bỏ dở thì session trả lời thay.
    expect(s.relay(107,s.walk(5,4330,4311))==Code::none,"đi tiếp");
    const auto stops=s.count(413);
    expect(s.until([&]{return s.connection->settle_control(now_ms(),1000);},3000)&&s.count(413)==stops+1,"dừng bằng đúng một gói 413");
    s.reply(162,text("5:39:1000:2000:1:0"));   // ClientManager.NotifyChangeMap: role:map:x:y:hướng:0
    expect(s.until([&]{return s.connection->transfer_waiting();},2000),"162 thứ hai");
    expect(s.until([&]{(void)s.connection->settle_control(now_ms(),1000);return s.count(123)==2;},3000),"session trả lời 162 thay người");
    const auto answer=ser::decode_message(s.connection->schema(),"scmap_change",s.sent.back().body);
    const auto field=[&](int tag){for(const auto& [k,v]:*answer)if(k==tag)return std::get<I>(v.data);return I(-99);};
    expect(answer&&s.sent.back().command==123&&field(1)==5&&field(2)==-1&&field(3)==39&&field(4)==1000&&field(5)==2000,
           "trả lời đúng map và tọa độ của 162");
    // Giao dịch (172) và gian hàng (175) người để mở: hủy đúng mã, đúng dạng 4 trường. Đã tự đóng thì không hủy thừa.
    const auto body_of=[&](int cmd){for(auto it=s.sent.rbegin();it!=s.sent.rend();++it)if(it->command==cmd)return std::string(it->body.begin(),it->body.end());return std::string{};};
    s.reply(172,text("77:9:5:3"));s.reply(175,text("0:5:1"));s.reply(150,text("moc"));
    const auto settled=[&]{return s.until([&]{return s.connection->settle_control(now_ms(),1000);},3000);};
    (void)s.until([]{return false;},100);
    expect(settled()&&s.count(172)==1&&body_of(172)=="5:9:4:77","hủy giao dịch đang mở");
    expect(s.count(175)==1&&body_of(175)=="5:3:0:","đóng gian hàng đang mở");
    expect(settled()&&s.count(172)==1&&s.count(175)==1,"hủy một lần");
    expect(s.relay(61234,text("a"))==Code::none,"người điều khiển lại");
    s.reply(172,text("78:5:9:3"));s.reply(172,text("78:9:5:4"));s.reply(175,text("0:5:1"));s.reply(175,text("0:5:3"));
    (void)s.until([]{return false;},100);
    expect(settled()&&s.count(172)==1&&s.count(175)==1,"bên kia hủy, server đã đóng gian hàng: không gửi thừa");
    s.reply(172,text("79:9:5:3"));
    expect(s.until([&]{return s.count(172)==2;},2000)&&body_of(172)=="5:9:4:79","người kia nhận lời sau khi đã trả bot: hủy ngay");
    // Người vừa qua cổng thì trả: chưa xong tới khi session vào hẳn map mới trên cùng phiên, và không gửi 413 của map cũ.
    expect(s.relay(107,s.walk(5,4340,4311))==Code::none&&s.relay(123,s.transfer(5,7))==Code::none,"đi rồi bấm cổng");
    const auto stopped=s.count(413);
    expect(!s.connection->settle_control(now_ms(),60000),"cổng chưa có trả lời: chưa trả được");
    s.reply(123,s.body("scmap_change",{{1,{I(5)}},{2,{I(7)}},{3,{I(39)}},{4,{I(1000)}},{5,{I(2000)}},{6,{I(1)}},{7,{I(-1)}},{8,{I(0)}}}));
    expect(s.until([&]{return s.connection->phase()!=contracts::ConnectionPhase::online;},2000),"đang vào map mới");
    expect(s.relay(107,move)==Code::changing_map&&!s.connection->settle_control(now_ms(),60000),"đang vào map: không gửi, chưa trả");
    expect(s.until([&]{return s.count(124)==2;},5000),"session tự gửi 124");
    s.reply(45019,s.body("g2_c_move_speed_changed",{{1,{I(5)}},{2,{I(15)}}}));
    expect(s.until([&]{return s.connection->settle_control(now_ms(),60000);},3000)&&s.count(413)==stopped&&s.at(12)==39,"vào map mới thì trả được");
    expect(!s.connection->ended(),"phiên vẫn sống");
    if(failures)return 1;
    std::cout<<"session-control-criteria=PASS\n";
    return 0;
}
