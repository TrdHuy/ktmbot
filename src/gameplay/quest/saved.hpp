#pragma once
// Văn bản trí nhớ qua lần khởi động lại (KiemTheMobile#363, AGENTS.md mục cùng tên): các trường cách nhau một dấu cách, chuỗi ghi kèm độ dài.
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <sstream>
#include <string>

namespace ktmbot::gameplay::quest {
class Saver {
    std::ostringstream out_;
public:
    explicit Saver(int version){out_.precision(17);out_<<version;}
    template<class T> Saver& operator<<(const T& v){out_<<' '<<v;return *this;}
    Saver& operator<<(const std::string& v){out_<<' '<<v.size()<<':'<<v;return *this;}
    [[nodiscard]] std::string text()const{return out_.str()+" .";}   // dấu chấm: biết văn bản không bị cắt
};
class Loader {
    std::istringstream in_;bool ok_=true;
public:
    explicit Loader(const std::string& text):in_(text){}
    template<class T> Loader& operator>>(T& v){if(!(in_>>v))ok_=false;return *this;}
    Loader& operator>>(std::string& v){
        std::size_t n=0;char colon=0;
        if(!(in_>>n)||!in_.get(colon)||colon!=':'||n>65536){ok_=false;return *this;}
        v.assign(n,'\0');if(!in_.read(v.data(),std::streamsize(n)))ok_=false;
        return *this;
    }
    // Số phần tử của một danh sách; hỏng thì 0.
    std::size_t count(){std::size_t n=0;*this>>n;if(n>4096)ok_=false;return ok_?n:0;}
    void reject(){ok_=false;}
    [[nodiscard]] bool ok()const{return ok_;}
    [[nodiscard]] bool done(){char dot=0;return ok_&&(in_>>dot)&&dot=='.'&&!(in_>>dot);}
};
inline void save(Saver& o,const PowerMark& m){
    o<<m.level<<m.gear.size();for(const auto& [slot,g]:m.gear)o<<slot<<g.first<<g.second;
    o<<m.skills.size();for(const auto& [id,level]:m.skills)o<<id<<level;
}
inline void load(Loader& i,PowerMark& m){
    i>>m.level;
    for(auto n=i.count();n--&&i.ok();){int a=0,b=0,c=0;i>>a>>b>>c;m.gear[a]={b,c};}
    for(auto n=i.count();n--&&i.ok();){int a=0,b=0;i>>a>>b;m.skills[a]=b;}
}
inline void save(Saver& o,const TooStrong& f){
    o<<f.map<<f.monster<<int(f.why)<<f.hp<<f.rate<<f.need_ms<<f.limit_ms<<f.fought_ms<<f.usual<<f.party;
}
inline void load(Loader& i,TooStrong& f){   // count đếm lại theo Hunter của phiên mới
    int why=-1;i>>f.map>>f.monster>>why>>f.hp>>f.rate>>f.need_ms>>f.limit_ms>>f.fought_ms>>f.usual>>f.party;
    if(why<int(PowerWhy::forecast)||why>int(PowerWhy::defeat))i.reject();else f.why=PowerWhy(why);
}
} // namespace ktmbot::gameplay::quest
