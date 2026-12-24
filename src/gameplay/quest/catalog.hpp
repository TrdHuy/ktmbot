#pragma once
// Read-only SystemTasks.xml index. No bot-side quest state or rewards are mutated.
#include <charconv>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::quest {
struct Task {
    int id=0, category=-1, prev=-1, next=-1;
    int min_level=0, max_level=-1, sex=0, faction=0;
    int source_npc=-1, destination_npc=-1, target_type=-1, target_npc=-1, target_num=0;
    int source_map=-1, destination_map=-1, target_map=-1;
    std::int64_t experience=0, silver=0, bound_silver=0, bound_coins=0;
    std::string title, props, question, target_position, reward_items, other_rewards, random_rewards;
};

// Only XML *metadata*, never an authoritative claim about an active/completed task.
class Catalog {
    std::map<int, Task> tasks_;
    std::string source_sha_;
    using Attributes = std::map<std::string,std::string>;

    static bool number(std::string_view s, int& out) {
        if (s.empty()) return false;
        auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),out);
        return ec==std::errc{} && end==s.data()+s.size();
    }
    static bool money(std::string_view s, std::int64_t& out) {
        if (s.empty()) return false;
        auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),out);
        return ec==std::errc{} && end==s.data()+s.size();
    }
    static bool xml_unescape(std::string_view raw, std::string& out) {
        for(std::size_t i=0;i<raw.size();) {
            if(raw[i]!='&'){out+=raw[i++];continue;}
            const auto end=raw.find(';',i+1);
            if(end==std::string_view::npos)return false;
            const auto name=raw.substr(i+1,end-i-1);
            if(name=="amp")out+='&'; else if(name=="lt")out+='<';
            else if(name=="gt")out+='>'; else if(name=="quot")out+='"';
            else if(name=="apos")out+='\'';
            else if(name.size()>1&&name[0]=='#') {
                auto digits=name.substr(1);int base=10;
                if(!digits.empty()&&(digits[0]=='x'||digits[0]=='X')){digits.remove_prefix(1);base=16;}
                if(digits.empty())return false;
                std::uint32_t code=0;
                const auto [p,ec]=std::from_chars(digits.data(),digits.data()+digits.size(),code,base);
                if(ec!=std::errc{}||p!=digits.data()+digits.size()||code==0||
                   code>0x10ffff||(code>=0xd800&&code<=0xdfff))return false;
                if(code<0x80)out+=static_cast<char>(code);
                else if(code<0x800){out+=static_cast<char>(0xc0|(code>>6));out+=static_cast<char>(0x80|(code&63));}
                else if(code<0x10000){out+=static_cast<char>(0xe0|(code>>12));out+=static_cast<char>(0x80|((code>>6)&63));out+=static_cast<char>(0x80|(code&63));}
                else {out+=static_cast<char>(0xf0|(code>>18));out+=static_cast<char>(0x80|((code>>12)&63));out+=static_cast<char>(0x80|((code>>6)&63));out+=static_cast<char>(0x80|(code&63));}
            }else return false;
            i=end+1;
        }
        return true;
    }
    static bool whitespace(char c){return c==' '||c=='\r'||c=='\n'||c=='\t';}
    // Strict start-tag attribute lexer, not regex: XML quotes may contain > or /.
    static bool attributes(std::string_view tag, Attributes& attrs) {
        std::size_t i=0;
        while(i<tag.size()) {
            while(i<tag.size()&&whitespace(tag[i]))++i;
            if(i==tag.size())break;
            if(tag[i]=='/'&&i+1==tag.size())break;
            const auto begin=i;
            while(i<tag.size()&&!whitespace(tag[i])&&tag[i]!='='&&tag[i]!='/')++i;
            if(i==begin)return false;
            std::string key(tag.substr(begin,i-begin));
            while(i<tag.size()&&whitespace(tag[i]))++i;
            if(i>=tag.size()||tag[i++]!='=')return false;
            while(i<tag.size()&&whitespace(tag[i]))++i;
            if(i>=tag.size()||(tag[i]!='\''&&tag[i]!='"'))return false;
            const char quote=tag[i++];const auto start=i;
            while(i<tag.size()&&tag[i]!=quote)++i;
            if(i>=tag.size())return false;
            std::string value;
            if(!xml_unescape(tag.substr(start,i-start),value))return false;
            if(!attrs.emplace(std::move(key),std::move(value)).second)return false;
            ++i;
        }
        return true;
    }
    static bool decode(const Attributes& a, Task& t) {
        const auto i=[&](const char* key, int& value, bool required=false)->bool {
            const auto it=a.find(key);
            return it==a.end()?!required:number(it->second,value);
        };
        const auto m=[&](const char* key,std::int64_t& value)->bool{
            const auto it=a.find(key);return it==a.end()||money(it->second,value);
        };
        if(!i("ID",t.id,true)||!i("TaskClass",t.category,true)||
           !i("PrevTask",t.prev,true)||!i("NextTask",t.next,true)||
           !i("MinLevel",t.min_level,true)||!i("MaxLevel",t.max_level,true)||
           !i("SexCondition",t.sex)||!i("OccupCondition",t.faction)||
           !i("SourceNPC",t.source_npc,true)||!i("DestNPC",t.destination_npc,true)||
           !i("TargetType",t.target_type,true)||!i("TargetNPC",t.target_npc)||
           !i("TargetNum",t.target_num)||!i("SourceMapCode",t.source_map)||
           !i("DestMapCode",t.destination_map)||!i("TargetMapCode",t.target_map)||
           !m("Experienceaward",t.experience)||!m("Bac",t.silver)||
           !m("BacKhoa",t.bound_silver)||!m("DongKhoa",t.bound_coins))return false;
        if(t.id<=0||t.min_level<0||t.max_level<t.min_level||t.prev==t.id||
           t.next==t.id||t.target_num<0||t.experience<0||t.silver<0||
           t.bound_silver<0||t.bound_coins<0)return false;
        const auto str=[&](const char* key,std::string& dest){
            const auto it=a.find(key);if(it!=a.end())dest=it->second;
        };
        str("Title",t.title);str("PropsName",t.props);str("QuestionTable",t.question);str("TargetPos",t.target_position);
        str("Taskaward",t.reward_items);str("OtherTaskaward",t.other_rewards);
        str("RandomTaskaward",t.random_rewards);
        return true;
    }
public:
    // Dựng catalog từ dữ liệu game (contracts::GameData) thay cho SystemTasks.xml: thêm từng nhiệm vụ đã kiểm.
    explicit Catalog(std::string source_sha={}):source_sha_(std::move(source_sha)){}
    bool add(Task task){return task.id>0&&task.max_level>=task.min_level&&tasks_.emplace(task.id,std::move(task)).second;}
    [[nodiscard]] const std::string& source_sha() const noexcept{return source_sha_;}
    [[nodiscard]] std::size_t size()const noexcept{return tasks_.size();}
    [[nodiscard]] const std::map<int,Task>& all()const noexcept{return tasks_;}
    [[nodiscard]] const Task* find(int id)const noexcept {
        auto it=tasks_.find(id);return it==tasks_.end()?nullptr:&it->second;
    }
    // Empty on missing links, cycles or mismatched prev/next: no fabricated chain step.
    [[nodiscard]] std::vector<int> chain(int start)const {
        std::vector<int> path;std::set<int> seen;
        for(auto task=find(start);task;task=find(task->next)) {
            if(!seen.insert(task->id).second)return {};
            path.push_back(task->id);
            if(task->next==-1||task->next==0)return path;
            auto next=find(task->next);
            if(!next||next->prev!=task->id)return {};
        }
        return path;
    }
    [[nodiscard]] static std::optional<Catalog> load(std::string_view xml,
                                                      std::string source_sha,std::string& error) {
        error.clear();
        if(source_sha.empty()){error="missing_config_sha";return {};}
        Catalog out;out.source_sha_=std::move(source_sha);
        if(xml.find("<Tasks") == std::string_view::npos){error="missing_tasks_root";return {};}
        std::size_t i=0;
        while((i=xml.find('<',i))!=std::string_view::npos) {
            if(xml.substr(i,4)=="<!--") {
                auto end=xml.find("-->",i+4);
                if(end==std::string_view::npos){error="unterminated_comment";return {};}
                i=end+3;continue;
            }
            if(xml.substr(i,5)!="<Task" || (i+5<xml.size()&&!whitespace(xml[i+5])&&xml[i+5]!='/'&&xml[i+5]!='>')){++i;continue;}
            std::size_t end=i+5;char quote=0;
            for(;end<xml.size();++end) {
                char c=xml[end];
                if(quote){if(c==quote)quote=0;}
                else if(c=='\''||c=='"')quote=c;
                else if(c=='>')break;
            }
            if(end==xml.size()||quote){error="unterminated_task";return {};}
            Attributes attrs;
            if(!attributes(xml.substr(i+5,end-i-5),attrs)){error="invalid_task_attributes";return {};}
            Task task;
            if(!decode(attrs,task)){error="invalid_task_fields";return {};}
            if(!out.tasks_.emplace(task.id,std::move(task)).second){error="duplicate_task_id";return {};}
            i=end+1;
        }
        if(out.tasks_.empty()){error="empty_catalog";return {};}
        return out;
    }
};
} // namespace ktmbot::gameplay::quest
