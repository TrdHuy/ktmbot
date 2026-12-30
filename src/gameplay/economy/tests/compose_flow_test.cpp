// Ghép Huyền Tinh với server giả làm đúng KT_TCPHandler_Equip.cs:193-275 và ItemEnhance.cs:681-893 (KiemTheMobile#380): đọc gói 50048 từ
// byte, trừ tiền, xóa đá, tạo viên, trả lời. Chạy túi thật của ba bot QA ngày 29/12/2026 cho tới lúc cường hóa lại được, và các ca hỏng.
// Tham số "real [thư mục resources/Config]" (hoặc KTMBOT_SERVER_CONFIG): cùng luồng trên config server thật; không có thì thoát 77.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;
using GameData=std::shared_ptr<const c::GameData>;

static GameData fixture_data(){
    auto d=std::make_shared<Data>();
    d->add_map(1,"village");d->add_map(87,"fight");d->gate_list={{87,1,{50,50},10,1,{60,60}}};
    const I value[]={100,360,1296,4665,16796,60466};
    for(int k=0;k<6;++k)for(auto [first,kind]:{std::pair{183,1},{385,114}}){
        c::ItemDef x;x.id=first+k;x.genre=18;x.detail=1;x.particular=kind;x.level=k+1;x.value=value[k];x.price=1;d->item_list[x.id]=x;
    }
    d->item_list[3403]=equip(3403,9,1,5,1);d->item_list[3177]=equip(3177,3,1,6,1);
    d->table.type_rate={{3,100},{9,100}};
    d->table.enhance_value={{1,400},{2,1000},{3,3000},{4,12000},{5,16000},{6,25000},{7,50000}};
    c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=6790;forge.map=1;d->service_list={forge};
    d->spots={{1,6790,{400,400}}};
    return d;
}
// Protobuf của CrystalStoneCompose / EquipEnhance: trường -> các số (danh sách packed hay không đều đọc được, như protobuf-net).
static std::map<int,std::vector<I>> fields(const std::string& body){
    std::map<int,std::vector<I>> out;std::size_t at=0;
    auto varint=[&]{std::uint64_t v=0;for(int s=0;;s+=7){const auto b=std::uint8_t(body.at(at++));v|=std::uint64_t(b&127)<<s;if(!(b&128))return I(v);}};
    while(at<body.size()){
        const auto tag=varint();const int field=int(tag>>3);
        if((tag&7)==0)out[field].push_back(varint());
        else{check((tag&7)==2,"kiểu dây lạ");const auto end=std::size_t(varint());for(const auto stop=at+end;at<stop;)out[field].push_back(varint());}
    }
    return out;
}

struct Server {
    GameData data;c::NpcService smith;c::NpcSpot spot;
    Mover mover;Buyer buyer;World w;std::unique_ptr<g::Outfitter> bot;
    std::vector<s::Object> bag;I next_db=1000;std::size_t seen=0;
    int composed=0,enhanced=0,talks=0;bool silent=false,lose_reply=false,late_bag=false;
    std::mt19937 dice{380};int roll=-1;   // -1: ngẫu nhiên 0..100 như GetRandomNumber
    static I at(const s::Object& r,int k){for(auto& [f,v]:r)if(f==k)return std::get<I>(v.data);return 0;}
    Server(GameData d,const std::string& extra=""):data(std::move(d)){
        for(const auto& x:data->services(c::NpcServiceKind::enhance)){
            const auto* m=data->map(x.map);const auto spots=data->npcs(x.npc);
            const auto it=std::ranges::find_if(spots,[&](const auto& p){return p.map==x.map;});
            if(m&&m->type=="village"&&it!=spots.end()){smith=x;spot=*it;break;}
        }
        check(smith.npc>0,"có Dã Luyện Đại Sư ở thôn");
        bot=configured(e::make_outfitter(data,{mover,buyer}),R"("equip":false,"sell":false,"enhance":true,"buy_gear_reserve":1000)"+(extra.empty()?"":","+extra));
        w.schema=*s::build_schema({{"c2_g_lua_npcdialog","int int int gift %text",{}},{"gift","int int int",{}},
                                   {"equip_enhance","int *int int",{}},{"crystal_stone_compose","*int int",{}}});
        w.bind(smith.map,int(spot.at.x),int(spot.at.y),57,3,1,0,100,380000,1471);w.now+=12000;w.npc(902,smith.npc,int(spot.at.x),int(spot.at.y));
        bag={goods(1,3403,1,0,6),goods(2,3177,1,1,3)};
    }
    I free()const{return 100-I(std::ranges::count_if(bag,[](const auto& r){return at(r,3)<0;}));}
    void add(int item,int n){for(int i=0;i<n;++i)bag.push_back(goods(next_db++,item));}
    void show(){w.put(bag);w.observe(*bot,130);}
    I forge(I db)const{for(auto& r:bag)if(at(r,1)==db)return at(r,4);return -1;}
    I money(int type){return w.w().character.role.number(type==0?41:7);}
    std::vector<s::Object> take(const std::vector<I>& dbs){
        std::vector<s::Object> out;
        for(auto& r:bag)if(at(r,3)<0&&std::ranges::count(dbs,at(r,1)))out.push_back(r);
        return out;
    }
    void reply(int command,const std::string& text){if(!lose_reply)w.observe(*bot,command,{},text);}
    void compose(const std::string& body){
        ++composed;if(silent)return;
        auto f=fields(body);const auto& dbs=f[1];const I type=f[2].empty()?0:f[2][0];
        check(type==0||type==1,"chỉ trả bằng bạc khóa hoặc bạc, không bao giờ đồng: loại "+std::to_string(type));
        const auto stones=take(dbs);
        check(!dbs.empty()&&stones.size()==dbs.size()&&std::set<I>(dbs.begin(),dbs.end()).size()==dbs.size(),"mọi viên gửi đi đều còn trong túi, không trùng");
        I total=0;for(auto& r:stones){const auto* d=data->item(int(at(r,2)));check(d&&d->genre==18&&d->detail==1,"chỉ gửi Huyền Tinh");total+=d->value;}
        const c::ItemDef *low=nullptr,*high=nullptr;const auto items=data->items();
        for(const auto& d:items)if(d.genre==18&&d.detail==1&&d.particular==1&&d.value<=total&&(!low||d.level>low->level))low=&d;
        for(const auto& d:items)if(low&&d.genre==18&&d.detail==1&&d.particular==1&&d.level==low->level+1)high=&d;
        check(low&&high,"server tìm được hai cấp kề nhau");
        const I fee=total/10;check(money(int(type))>=fee,"đủ tiền công");
        w.w().character.role.set(type==0?41:7,money(int(type))-fee);
        const double p=double(high->value-total)*100/double(high->value-low->value);const int low_rate=int(p+0.5);
        const int r=roll>=0?roll:int(dice()%101);
        std::erase_if(bag,[&](const auto& x){return std::ranges::count(dbs,at(x,1))>0;});
        add(r<low_rate?low->id:high->id,1);
        if(late_bag){reply(50048,"1");return;}
        show();reply(50048,"1");
    }
    void enhance(const std::string& body){
        auto f=fields(body);const I db=f[1].at(0);const auto stones=take(f[2]);check(stones.size()==f[2].size(),"đá cường hóa còn trong túi");
        std::vector<int> ids;for(auto& r:stones)ids.push_back(int(at(r,2)));
        I item=0;for(auto& r:bag)if(at(r,1)==db)item=at(r,2);
        const auto q=e::enhance_quote(*data,int(item),int(forge(db)),ids);
        check(q&&q->true_prob>=100&&q->true_prob<=120,"cường hóa trong 100–120 %");
        const auto dbs=f[2];std::erase_if(bag,[&](const auto& x){return std::ranges::count(dbs,at(x,1))>0;});
        for(auto& r:bag)if(at(r,1)==db)for(auto& [k,v]:r)if(k==4)v=n(forge(db)+1);
        ++enhanced;show();w.observe(*bot,50047,{},"1");
    }
    void serve(){
        while(seen<w.sent.size()){
            const auto f=w.sent[seen++];
            if(f.command==50048)compose(f.body);else if(f.command==50047)enhance(f.body);else{++talks;w.menu(*bot,902,{});}
        }
    }
    void run(int ticks){for(int i=0;i<ticks;++i){check(w.tick(*bot,800)!=c::TickResult::failed,"Outfitter không dừng");serve();}}
};

// Túi thật của ba bot QA: viên cấp 1, 2, 5, 6; phần còn lại là món khác cho đầy 100 ô.
struct Bag{const char* bot;int l1,l2,l5,l6;};
static const Bag qa[]={{"50 viên cấp 1",50,5,5,3},{"52 viên cấp 1",52,9,7,3},{"54 viên cấp 1",54,9,6,3}};
static void load(Server& x,const Bag& b){
    x.add(385,b.l1);x.add(386,b.l2);x.add(187,b.l5);x.add(188,b.l6);
    x.add(3403,int(x.free()));   // món khác, không phải Huyền Tinh
    x.show();
}
static void qa_bags(const GameData& data){
    for(const auto& b:qa)for(int roll:{0,100,-1}){
        Server x(data);x.roll=roll;load(x,b);check(x.free()==0,"túi đầy 100/100");
        auto big=[&]{return std::ranges::count_if(x.bag,[](const auto& r){return Server::at(r,2)==187||Server::at(r,2)==188;});};
        const auto keep=big();x.run(40);
        check(x.free()>40,std::string(b.bot)+": trống "+std::to_string(x.free())+" ô");
        check(x.composed==1&&big()==keep,std::string(b.bot)+": một lần ghép là đủ, không đụng viên cấp 5, 6");
        const auto sent=x.w.sent.size();x.run(100);check(x.w.sent.size()==sent,"đủ ô rồi thì thôi, không lặp");
        if(roll>=0)continue;
        // Đi săn tiếp: mỗi vòng nhặt viên cấp 1 đầy túi rồi về thôn, tới khi áo lên +4.
        int trips=0;while(x.forge(2)<4&&trips<6){x.add(385,int(x.free()));x.show();x.run(60);++trips;}
        check(x.forge(2)>=4,std::string(b.bot)+": cường hóa tiếp được");
        std::cout<<b.bot<<": áo +"<<x.forge(2)<<" sau "<<trips<<" chuyến, "<<x.composed<<" lần ghép\n";
    }
}

static int real(const char* path){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=path?path:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const GameData data=ktmbot::gamedata::load_game_data(root,error);check(bool(data),error);
    const auto step=e::enhance_quote(*data,3177,3,std::vector<int>(108,385));
    check(step&&step->true_prob==100&&step->money==1200,"config thật: áo +3 lên +4 cần giá trị 10.800");
    qa_bags(data);
    std::cout<<"compose_real_config=PASS checks="<<checks<<"\n";return 0;
}

int main(int argc,char** argv){try{
    if(argc>1&&std::string(argv[1])=="real")return real(argc>2?argv[2]:nullptr);
    const auto data=fixture_data();
    qa_bags(data);
    {   // Ghép xong vẫn thiếu ô thì ghép tiếp; đủ ô, hoặc hết viên ghép được mà vẫn thiếu ô, thì dừng.
        auto level1=[](Server& x){return std::ranges::count_if(x.bag,[](const auto& r){return Server::at(r,2)==385;});};
        Server x(data,R"("sell_free_slots":60)");x.add(385,99);x.add(188,1);x.roll=100;x.show();x.run(150);
        check(x.composed==2&&level1(x)==7&&x.free()==90,"99 viên cấp 1: ghép hai lần, còn "+std::to_string(level1(x))+" viên");
        Server y(data,R"("sell_free_slots":60)");y.add(385,46);y.add(188,1);y.add(3403,int(y.free()));y.roll=100;y.show();y.run(150);
        check(y.composed==1&&level1(y)==0&&y.free()==45,"hết viên ghép được: dừng dù còn thiếu ô");
    }
    {   // Hết bạc khóa: trả bằng bạc thường, ví bạc khóa không đổi.
        Server x(data);x.w.w().character.role.set(41,1000);x.w.w().character.role.set(7,5000);load(x,qa[1]);x.run(20);
        check(x.composed==1&&x.money(0)==1000&&x.money(1)==4540,"trả 460 bạc thường");
        Server y(data);y.w.w().character.role.set(41,1000);y.w.w().character.role.set(7,1459);load(y,qa[1]);y.run(20);
        check(y.w.sent.empty(),"cả hai ví không đủ bạc dư: không ghép, không dùng đồng");
    }
    {   // Mất trả lời dù server đã ghép: không gửi lại trong phiên, kể cả khi túi đầy lại; phiên sau tính từ túi mới.
        Server x(data);x.lose_reply=true;x.roll=100;load(x,qa[1]);x.run(30);check(x.composed==1,"đã gửi một lần");
        x.add(385,15);x.add(3403,int(x.free()));x.show();x.run(60);   // 8.505 + 1.500: chưa đủ 10.800 để cường hóa
        check(x.composed==1&&x.enhanced==0&&x.free()==0,"không gửi lại mù");
        x.lose_reply=false;++x.w.id.connection_generation;x.w.now+=12000;x.show();x.run(60);
        check(x.composed==2&&x.free()>5,"phiên sau ghép lại, chỉ với viên còn trong túi: "+std::to_string(x.composed)+" lần, trống "+std::to_string(x.free()));
    }
    {   // Server im lặng, không ghép: phiên này thôi.
        Server x(data);x.silent=true;load(x,qa[1]);x.run(60);check(x.composed==1&&x.free()==0,"im lặng: gửi đúng một lần");
    }
    {   // Trả lời tới trước khi túi đổi: chưa coi là xong, không gửi lại chính các viên đó.
        Server x(data);x.late_bag=true;load(x,qa[1]);std::ostringstream said;auto* old=std::cout.rdbuf(said.rdbuf());
        try{for(int i=0;i<8&&!x.composed;++i)x.run(1);x.run(1);}catch(...){std::cout.rdbuf(old);throw;}
        const bool early=said.str().find("COMPOSED")!=std::string::npos;x.show();x.run(1);std::cout.rdbuf(old);
        check(x.composed==1&&!early&&said.str().find("main-outfit=COMPOSED stones=46 money=460\n")!=std::string::npos,"đợi túi đổi rồi mới ghi COMPOSED");
        x.run(40);check(x.composed==1,"không ghép lại");
    }
    {   // Đầy túi ở bãi, đủ đá cường hóa nhưng không có dịp: về tới thôn thì cường hóa trước, không đem đá đó đi ghép.
        Server x(data,R"("buy_gear_occasions":["town"])");auto& role=x.w.w().character.role;
        role.set(12,87);role.set(13,100);role.set(14,100);x.add(385,76);x.add(386,9);x.add(3403,int(x.free()));x.show();
        x.run(3);check(!x.mover.goals.empty()&&x.mover.goals.back().map==x.smith.map&&x.w.sent.empty(),"đi về thôn, chưa gửi gì");
        role.set(12,x.smith.map);role.set(13,I(x.spot.at.x));role.set(14,I(x.spot.at.y));x.run(20);
        check(x.enhanced==1&&x.composed==0&&x.forge(2)==4,"cường hóa trước, không ghép");
    }
    std::cout<<"compose_flow=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"compose_flow=FAIL "<<ex.what()<<"\n";return 1;}}
