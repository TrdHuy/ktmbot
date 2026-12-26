// Contract KiemTheMobile#308 trên config server thật: cấp 10 tới 130 đều phải có bãi luyện. In bãi được chọn theo từng đoạn cấp.
// Không có config thì bỏ qua (mã 77).
#include "../contract/quest.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
namespace q=ktmbot::gameplay::quest;

int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const auto data=ktmbot::gamedata::load_game_data(root,error);
    if(!data){std::cerr<<"FAIL: nạp config thật: "<<error<<"\n";return 1;}
    int bad=0;
    // Bot hồi sinh về map 6. Số đo thật của ktt521c663: chừng 250 sát thương mỗi giây, 3,5 giây giữa hai con.
    for(const auto& [name,pace]:std::vector<std::pair<const char*,q::Pace>>{{"chưa đo được",{}},{"250 mỗi giây",{250,3.5}},{"1.000 mỗi giây",{1000,3.5}}}){
        std::string last;int from=0;
        const auto flush=[&](int to){if(!last.empty())std::cout<<name<<" | "<<from<<(to>from?"–"+std::to_string(to):"")<<" | "<<last<<"\n";};
        for(int level=10;level<=130;++level){
            const auto g=q::training_ground(*data,6,level,pace,{});std::ostringstream row;
            if(!g){row<<"KHÔNG CÓ BÃI";++bad;}
            else for(const auto& s:data->spawns(g->monster))if(s.map==g->map){
                row<<"map "<<g->map<<", "<<s.name<<" ("<<g->monster<<") cấp "<<g->level<<", "<<s.max_hp<<" máu";
                if(s.max_hp>50000){row<<" SAI: quái có tên riêng, hạ quá lâu";++bad;}
                if(level>=51&&level<=54&&g->level!=45){row<<" SAI: phải là bãi cấp 45";++bad;}
            }
            if(row.str()!=last){flush(level-1);last=row.str();from=level;}
        }
        flush(130);
    }
    std::cout<<"training-ground-real-config="<<(bad?"FAIL":"PASS")<<" bad="<<bad<<"\n";return bad?1:0;
}
