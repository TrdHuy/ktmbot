// Bảng kỹ năng (KiemTheMobile#340, AGENTS.md combat): người quản lý chỉ định chiêu, Hunter với server giả (skill_sim.hpp).
#include "skill_sim.hpp"
using namespace sim;
namespace {
constexpr int weak_aura=70,passive=90;
// Nhánh của skill_sim thêm vòng sáng cấp thấp hơn và một chiêu bị động.
std::shared_ptr<Data> panel_field(){
    auto d=field();d->skill_list[weak_aura]=def(weak_aura,4,20,true,true);
    auto k=def(passive,3,40,true,false);k.target_self=false;d->skill_list[passive]=k;
    auto& route=d->faction_list[0].routes[0].skills;route.push_back(weak_aura);route.push_back(passive);
    return d;
}
struct Panel : Sim {
    explicit Panel(const std::string& config="{}",std::optional<std::string> bar=std::string("-1|-1|-1|-1|-1|-1|-1|-1|-1|-1")):
        Sim(config,std::move(bar),panel_field()){levels[weak_aura]=5;table();}
    [[nodiscard]] std::vector<int> attacks_from(std::size_t from)const{
        std::vector<int> o;for(auto i=from;i<shots.size();++i)if(shots[i].command==45009&&shots[i].skill!=support)o.push_back(shots[i].skill);return o;}
    [[nodiscard]] long sent(const std::string& body)const{
        return std::count_if(shots.begin(),shots.end(),[&](auto& x){return x.command==45003&&x.body==body;});}
    [[nodiscard]] std::vector<std::string> states()const{
        std::vector<std::string> o;std::istringstream in(out.str());for(std::string line;std::getline(in,line);)if(line.starts_with("skills=STATE"))o.push_back(line);return o;}
};
bool all_are(const std::vector<int>& list,int skill){return !list.empty()&&std::all_of(list.begin(),list.end(),[&](int x){return x==skill;});}

void turned_off(){   // Chiêu bị tắt không bao giờ ra, kể cả để đo.
    Panel f("{\"skill_off\":[\"24\"]}");f.attacks(15);
    CHECK(all_are(f.attacks_from(0),old_skill),"24 bị tắt thì chỉ dùng 21");
    CHECK((f.bars()==std::vector<std::string>{"21|177|-1|-1|-1|-1|-1|-1|-1|-1"}),"chiêu bị tắt không tự lên thanh");
    Panel g("{\"skill_off\":[\"177\"]}");g.attacks(3);
    {auto& f=g;CHECK(f.count(45009,support)==0&&f.count(45003,aura)==1,"tắt chiêu bổ trợ, vòng sáng vẫn bật");}
}
void all_off(){   // Tắt hết: còn đòn thường, không đứng yên.
    Panel f("{\"skill_off\":[\"24\",\"21\",\"1\"]}");f.attacks(5);
    CHECK(all_are(f.attacks_from(0),basic)&&f.hits()==5,"đòn thường không tắt được");
}
void priority(){   // Chưa đo đủ 10 đòn vẫn đứng đúng chỗ đã đặt.
    Panel f("{\"skill_priority\":[\"21\"]}");f.attacks(25);
    CHECK(all_are(f.attacks_from(0),old_skill),"chiêu ưu tiên dùng trước, không nhường cho chiêu cần đo");
    CHECK(f.said("ORDER skills=21:-,24:- task=")==1,"log đúng thứ tự đang dùng");
    Panel g("{\"skill_priority\":[\"21\"],\"skill_off\":[\"21\"]}");g.attacks(5);
    {auto& f=g;CHECK(all_are(f.attacks_from(0),strong),"vừa ưu tiên vừa tắt: tắt");}
    Panel b("{\"skill_priority\":[\"21\"],\"hunt_skill_order\":\"basic_only\"}");b.attacks(5);
    {auto& f=b;CHECK(all_are(f.attacks_from(0),basic),"basic_only bỏ qua ưu tiên");
        CHECK(f.bars().front().starts_with("24|21|"),"basic_only: ưu tiên cũng không đổi thứ tự trên thanh");}
    for(const char* order:{"strongest","route_order"}){
        Panel p("{\"skill_priority\":[\"21\"],\"hunt_skill_order\":\""+std::string(order)+"\"}");p.attacks(5);
        auto& f=p;CHECK(all_are(f.attacks_from(0),old_skill),order);}
}
void cooling(){   // Chiêu ưu tiên đang hồi thì dùng chiêu kế, hồi xong lại dùng nó.
    Panel f("{\"skill_priority\":[\"21\",\"24\"]}");f.cooldown[old_skill]=3000;f.attacks(15,60);
    const auto all=f.attacks_from(0);
    CHECK(all[0]==old_skill&&all[1]==strong,"đang hồi: chiêu kế");
    CHECK(std::count(all.begin(),all.end(),old_skill)>=3&&std::count(all.begin(),all.end(),basic)==0,"hồi xong thì dùng lại");
}
void change_while_fighting(){   // Đổi giữa trận: đòn kế tiếp theo cài đặt mới, cùng con quái, không vào lại game.
    Panel f;f.attacks(4);CHECK(all_are(f.attacks_from(0),strong),"đang đánh 24");
    f.run(0.2);auto at=f.shots.size();const auto hits=f.hits();f.configure("{\"skill_off\":[\"24\"]}");while(f.hits()==hits)f.step();
    CHECK(f.said("ORDER skills=21:- task=")==1,"log thứ tự mới ngay khi ra đòn đầu, không đợi có số đo mới");f.attacks(7);
    CHECK(all_are(f.attacks_from(at),old_skill),"tắt 24: đòn kế là 21");
    at=f.shots.size();f.configure("{\"skill_priority\":[\"24\"]}");f.attacks(10);
    CHECK(all_are(f.attacks_from(at),strong),"bật lại và ưu tiên 24");
    CHECK(f.said("ORDER skills=21:- task=")==1&&f.said("ORDER skills=24:-,21:- task=")==1,"đổi chỉ định thì log thứ tự mới");
}
void forget_refusal(){   // Quái bị bỏ vì quá sức: đổi chiêu tắt hay ưu tiên thì được thử lại, đổi khóa khác thì không.
    for(const char* key:{"\"skill_off\":[\"24\"]","\"skill_priority\":[\"21\"]"}){
        Panel f;const auto set=[&](const std::string& extra){f.h->set_behavior_config(fixture::behavior("{\"build_branch\":1"+extra+"}"));};
        const auto ask=[&]{return f.h->hunt({map_id,quest,40,0,0,"361"});};
        set("");f.run(240);CHECK(f.h->too_strong()&&!ask(),"200.000 máu là quá sức");
        set(",\"skill_bar\":[\"1:21\"]");CHECK(!ask(),"đổi thanh kỹ năng không làm bot mạnh lên");
        set(std::string(",")+key);CHECK(ask(),std::string("được thử lại sau khi đổi ")+key);
    }
}
void aura_off(){   // Tắt vòng sáng đang bật: hủy ngay một lần, con sau dùng vòng sáng kế đã học.
    Panel f;f.attacks(3);CHECK(f.sent("61_1")==1&&f.sent("70_1")==0,"vòng sáng cấp cao nhất");
    f.configure("{\"skill_off\":[\"61\"]}");f.attacks(6);
    CHECK(f.sent("61_0")==1&&f.said("main-hunt=BUFF skill=61 level=13 result=off")==1,"gửi lệnh hủy một lần");
    Panel mute;mute.attacks(3);mute.silent=true;mute.configure("{\"skill_off\":[\"61\"]}");mute.attacks(8);
    CHECK(mute.sent("61_0")==1,"server chưa bỏ buff thì cũng không gửi lặp");
    f.mob(102);f.attacks(12);CHECK(f.sent("70_1")==1&&f.sent("61_1")==1&&f.sent("61_0")==1,"vòng sáng kế");
    f.configure("{}");f.mob(103);f.attacks(15);CHECK(f.sent("61_1")==2,"bật lại");
    f.configure("{\"skill_off\":[\"61\"]}");f.attacks(18);CHECK(f.sent("61_0")==2,"tắt lần nữa thì hủy lần nữa");
}
void bar(){
    Panel f("{\"skill_bar\":[\"1:21\",\"1:24\",\"5:177\",\"6:999\"]}");f.attacks(3);
    CHECK((f.bars()==std::vector<std::string>{"21|24|-1|-1|177|-1|-1|-1|-1|-1"}),"ghim ô 1, 5; ô lặp lấy mục đầu; chưa học thì bỏ; ô khác tự xếp");
    f.configure("{\"skill_bar\":[\"1:24\"]}");f.attacks(6);
    CHECK(f.bars().size()==2&&f.bars().back()=="24|21|-1|-1|177|-1|-1|-1|-1|-1","đổi lúc đang chơi: "+f.bars().back());
    f.configure("{\"skill_bar\":[\"1:21\",\"2:24\"]}");f.attacks(9);
    CHECK(f.bars().size()==3&&f.bars().back()=="21|24|-1|-1|177|-1|-1|-1|-1|-1","đổi lại như cũ thì gửi lại");
    Panel only("{\"skill_bar\":[\"2:21\"],\"skill_bar_auto\":false}","24|-1|6|-1|-1|-1|-1|-1|-1|-1");only.attacks(3);
    {auto& f=only;CHECK((f.bars()==std::vector<std::string>{"24|21|6|-1|-1|-1|-1|-1|-1|-1"}),"tắt tự xếp thì chỉ đặt ô chỉ định");}
}
void state_line(){
    Panel f;f.role().set(49,I(3));f.step();
    CHECK(f.states().size()==1&&f.states()[0]=="skills=STATE faction=3 route=1 points=3 "
          "rows=24:2:3:-1:0:use,21:20:20:-1:0:use,61:13:13:-1:0:idle,177:14:13:-1:0:idle,70:5:20:-1:0:idle,90:0:13:-1:0:idle","ghi khi vào game");
    f.w.receiver.world.population.monsters.clear();f.run(15);const auto settled=f.states().size();
    CHECK(settled==2,"vòng sáng vừa bật thì ghi lại");f.run(30);CHECK(f.states().size()==settled,"không đổi thì không ghi lại");
    f.mob(102);f.attacks(3);f.run(12);
    const auto now=f.states().back();
    CHECK(now.find("24:2:3:300:")!=std::string::npos&&now.find("61:13:13:-1:0:on")!=std::string::npos&&now.find("177:14:13:-1:0:on")!=std::string::npos,"số đo và buff");
    f.configure("{\"skill_off\":[\"24\",\"61\"],\"skill_priority\":[\"21\"]}");f.run(12);
    const auto off=f.states().back();
    CHECK(off.find("rows=21:")!=std::string::npos&&off.find("24:2:3:300:10:off")!=std::string::npos&&off.find("61:13:13:-1:0:off")!=std::string::npos,"tắt: còn số đo, đứng sau");
}
void state_gap(){   // Hai dòng cách nhau ít nhất 10 giây dù số đo đổi liên tục.
    Panel f;const auto from=f.w.now;std::vector<std::uint64_t> at;
    while(f.w.now<from+60000){f.step();if(f.states().size()>at.size())at.push_back(f.w.now);}
    CHECK(at.size()>=3,"ghi khi đổi");
    for(std::size_t i=1;i<at.size();++i)CHECK(at[i]-at[i-1]>=9500,"cách nhau 10 giây");   // giờ server giả nhích trong nhịp
    // Bot không săn (đi mua, người đang điều khiển): vẫn ghi khi có gói server.
    Panel g;g.h->stop();g.buff(support,true);{auto& f=g;CHECK(f.states().size()==1&&f.states()[0].find("177:14:13:-1:0:on")!=std::string::npos,"không cần đang săn");}
}
void no_faction(){
    Panel f;f.role().set(4,I(0));f.step();CHECK(f.states().size()==1&&f.states()[0]=="skills=STATE faction=0 route=0 points=0 rows=","chưa vào phái");
}
}
int main(){try{
    turned_off();all_off();priority();cooling();change_while_fighting();forget_refusal();aura_off();bar();state_line();state_gap();no_faction();
    std::cout<<"skill-panel-sim=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"skill-panel-sim=FAIL "<<e.what()<<"\n";return 1;}}
