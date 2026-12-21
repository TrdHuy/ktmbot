#pragma once
// Cấu hình B3: policy phái/nhánh/ưu tiên kỹ năng và danh mục Faction.xml.
// Không có bảng phái, nhánh hay thứ tự kỹ năng viết cứng trong code: mọi giá trị
// đến từ file policy do người vận hành cấp và từ Faction.xml của GameServer.
#include "selection.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace ktmbot::gameplay::build {
// File policy dạng khóa=giá trị, mỗi dòng một khóa; dòng trống và dòng bắt đầu
// bằng '#' bị bỏ qua. Khóa lạ, khóa trùng (trừ skill) hoặc số ngoài khoảng đều bị từ chối.
//   faction=<id phái>        bắt buộc
//   branch=<id nhánh>        bắt buộc
//   npc=<mã NPC chưởng môn>  bắt buộc cho FactionSession (mã mẫu NPC trong hội thoại)
//   choice=<id lựa chọn>     bắt buộc cho FactionSession (lựa chọn "xin nhận một lạy")
//   skill=<id>:<cấp mục tiêu> lặp lại, thứ tự dòng là thứ tự ưu tiên
//   attempts=<1..5>          số lần gửi tối đa; mặc định 1. Chỉ gửi lại khi lần trước đã
//                            được chứng minh là chưa áp dụng (đăng nhập lại thấy trạng thái cũ)
//   wait_ms=<1000..600000>   thời gian chờ điều kiện đầu vào và chờ đăng nhập lại; mặc định 30000
//   min_level=<0..200>       cấp tối thiểu; mặc định 0 (nguồn: MinLevel của nhiệm vụ trong SystemTasks.xml)
struct ProgressionPolicy {
    Preference preference;
    int npc=0, choice=0, attempts=1, min_level=0;
    std::uint64_t wait_ms=30000;

    [[nodiscard]] static ProgressionPolicy parse(std::string_view text) {
        ProgressionPolicy out;
        std::set<std::string> seen;
        std::istringstream in{std::string(text)};
        std::string line;
        const auto number=[](const std::string& s,long long lo,long long hi)->long long {
            long long v=0;
            auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
            if (s.empty() || ec!=std::errc{} || end!=s.data()+s.size() || v<lo || v>hi)
                throw std::runtime_error("policy B3: giá trị số không hợp lệ: "+s);
            return v;
        };
        while (std::getline(in,line)) {
            while (!line.empty() && (line.back()=='\r' || line.back()==' ' || line.back()=='\t')) line.pop_back();
            std::size_t start=line.find_first_not_of(" \t");
            if (start==std::string::npos || line[start]=='#') continue;
            line.erase(0,start);
            const auto eq=line.find('=');
            if (eq==std::string::npos) throw std::runtime_error("policy B3: dòng thiếu '='");
            const auto key=line.substr(0,eq), value=line.substr(eq+1);
            if (key!="skill" && !seen.insert(key).second) throw std::runtime_error("policy B3: khóa trùng: "+key);
            if (key=="faction") out.preference.faction=int(number(value,1,1000000));
            else if (key=="branch") out.preference.branch=int(number(value,1,1000000));
            else if (key=="npc") out.npc=int(number(value,1,100000000));
            else if (key=="choice") out.choice=int(number(value,1,100000000));
            else if (key=="attempts") out.attempts=int(number(value,1,5));
            else if (key=="wait_ms") out.wait_ms=std::uint64_t(number(value,1000,600000));
            else if (key=="min_level") out.min_level=int(number(value,0,200));
            else if (key=="skill") {
                const auto colon=value.find(':');
                if (colon==std::string::npos) throw std::runtime_error("policy B3: skill phải có dạng id:cấp");
                SkillPriority p{int(number(value.substr(0,colon),1,100000000)),
                                int(number(value.substr(colon+1),1,1000))};
                for (const auto& old:out.preference.skills)
                    if (old.id==p.id) throw std::runtime_error("policy B3: skill trùng id");
                out.preference.skills.push_back(p);
            } else throw std::runtime_error("policy B3: khóa lạ: "+key);
        }
        if (out.preference.faction<=0 || out.preference.branch<=0)
            throw std::runtime_error("policy B3: thiếu faction hoặc branch");
        return out;
    }
    [[nodiscard]] static ProgressionPolicy load(const std::filesystem::path& file) {
        std::ifstream in(file,std::ios::binary);
        if (!in) throw std::runtime_error("policy B3: không đọc được file");
        std::string text((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
        return parse(text);
    }
};

namespace detail {
// Bộ tách thẻ XML tối thiểu: đủ cho Faction.xml / SkillData.xml, nơi thuộc tính
// luôn nằm trong ngoặc kép và không có CDATA. Gặp định dạng lạ thì trả false.
template<class Visit>
[[nodiscard]] inline bool scan_tags(std::string_view xml,Visit&& visit) {
    std::size_t i=0;
    while ((i=xml.find('<',i))!=std::string_view::npos) {
        if (xml.substr(i,4)=="<!--") {
            const auto end=xml.find("-->",i+4);
            if (end==std::string_view::npos) return false;
            i=end+3;continue;
        }
        if (xml.substr(i,2)=="<?") {
            const auto end=xml.find("?>",i+2);
            if (end==std::string_view::npos) return false;
            i=end+2;continue;
        }
        std::size_t end=i+1;char quote=0;
        for (;end<xml.size();++end) {
            const char c=xml[end];
            if (quote) {if (c==quote) quote=0;}
            else if (c=='"' || c=='\'') quote=c;
            else if (c=='>') break;
        }
        if (end>=xml.size() || quote) return false;
        auto body=xml.substr(i+1,end-i-1);
        i=end+1;
        const bool closing=!body.empty() && body.front()=='/';
        if (closing) {visit(std::string_view(body.substr(1)),std::map<std::string,std::string>{},true);continue;}
        if (!body.empty() && body.back()=='/') body.remove_suffix(1);
        std::size_t p=0;
        while (p<body.size() && body[p]!=' ' && body[p]!='\t' && body[p]!='\r' && body[p]!='\n') ++p;
        const auto name=body.substr(0,p);
        std::map<std::string,std::string> attrs;
        while (p<body.size()) {
            while (p<body.size() && (body[p]==' ' || body[p]=='\t' || body[p]=='\r' || body[p]=='\n')) ++p;
            if (p>=body.size()) break;
            const auto k0=p;
            while (p<body.size() && body[p]!='=' && body[p]!=' ') ++p;
            const std::string key(body.substr(k0,p-k0));
            while (p<body.size() && body[p]==' ') ++p;
            if (p>=body.size() || body[p++]!='=') return false;
            while (p<body.size() && body[p]==' ') ++p;
            if (p>=body.size() || (body[p]!='"' && body[p]!='\'')) return false;
            const char q=body[p++];const auto v0=p;
            while (p<body.size() && body[p]!=q) ++p;
            if (p>=body.size()) return false;
            if (!attrs.emplace(key,std::string(body.substr(v0,p-v0))).second) return false;
            ++p;
        }
        visit(name,attrs,false);
    }
    return true;
}
[[nodiscard]] inline std::optional<int> to_int(const std::map<std::string,std::string>& a,const char* key) {
    const auto it=a.find(key);
    if (it==a.end() || it->second.empty()) return {};
    int v=0;
    auto [end,ec]=std::from_chars(it->second.data(),it->second.data()+it->second.size(),v);
    if (ec!=std::errc{} || end!=it->second.data()+it->second.size()) return {};
    return v;
}
} // namespace detail

// Nạp Config/KT_Faction/Faction.xml. Cấu trúc theo GameServer KFaction.cs:
// <Faction ID Elemental Gender><Sub ID IsPhysical><Skill ID/></Sub></Faction>.
// `config_sha` phải do bên cấp tài sản QA tính trên đúng file này.
[[nodiscard]] inline std::optional<Catalog> load_faction_catalog(std::string_view xml,std::string config_sha,
                                                                 std::string& error) {
    error.clear();
    if (config_sha.empty()) {error="missing_config_sha";return {};}
    Catalog out;out.config_sha=std::move(config_sha);
    Faction* faction=nullptr;Branch* branch=nullptr;
    bool bad=false;
    const bool ok=detail::scan_tags(xml,[&](std::string_view name,const auto& a,bool closing){
        if (bad) return;
        if (closing) {
            if (name=="Sub") branch=nullptr;
            else if (name=="Faction") {faction=nullptr;branch=nullptr;}
            return;
        }
        if (name=="Faction") {
            auto id=detail::to_int(a,"ID"),gender=detail::to_int(a,"Gender"),element=detail::to_int(a,"Elemental");
            if (!id || *id<0 || !gender || !element || out.factions.contains(*id)) {bad=true;return;}
            faction=&out.factions[*id];faction->id=*id;faction->gender_limit=*gender;faction->element=*element;
        } else if (name=="Sub") {
            auto id=detail::to_int(a,"ID");auto phys=a.find("IsPhysical");
            if (!faction || !id || *id<=0 || phys==a.end()) {bad=true;return;}
            for (const auto& b:faction->branches) if (b.id==*id) {bad=true;return;}
            faction->branches.push_back({*id,phys->second=="1",{}});
            branch=&faction->branches.back();
        } else if (name=="Skill" && branch) {
            auto id=detail::to_int(a,"ID");
            if (!id || *id<=0) {bad=true;return;}
            branch->skill_ids.push_back(*id);
        }
    });
    if (!ok || bad || out.factions.empty()) {error="invalid_faction_xml";return {};}
    return out;
}
} // namespace ktmbot::gameplay::build
