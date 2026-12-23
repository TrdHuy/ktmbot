#pragma once
#include "contract/observability.hpp"
#include "../../libs/gametypes/src/contract/trace.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <memory>
#include <ostream>
#include <sstream>
#include <streambuf>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

// Per-bot trace. Every bot always keeps its last lines in memory; they reach
// disk only when that bot fails, or continuously while its switch is on.
// Callers must never pass credentials, tokens or packet bodies.
namespace ktmbot::observability {
// Tùy chọn đầy đủ của cài đặt; TraceOptions trong contract chỉ có phần dùng chung.
struct BotTraceOptions {
    std::filesystem::path directory;
    std::size_t lines=0;          // kept in memory for each bot
    std::uint64_t bot_bytes=0;    // disk ceiling for each bot, all its files together
};
inline std::string local_stamp(){
    const auto now=std::chrono::system_clock::now();
    const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const std::time_t seconds=ms/1000;std::tm parts{};localtime_r(&seconds,&parts);
    char day[32],zone[8],out[48];
    std::strftime(day,sizeof day,"%Y-%m-%dT%H:%M:%S",&parts);std::strftime(zone,sizeof zone,"%z",&parts);
    std::snprintf(out,sizeof out,"%s.%03d%s",day,int(ms%1000),zone);return out;
}
// Append-only file with one older generation. Any error closes it: losing
// diagnostics is acceptable, stopping the bot for them is not.
class BoundedFile {
    std::filesystem::path path_;
    std::uint64_t limit_=0,size_=0;
    int fd_=-1;bool failed_=false;std::string buffer_;
    bool open(){
        if(fd_>=0)return true;
        if(failed_)return false;
        std::error_code error;std::filesystem::create_directories(path_.parent_path(),error);
        if(!error)(void)::chmod(path_.parent_path().c_str(),0700);
        fd_=::open(path_.c_str(),O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC|O_NOFOLLOW,0600);
        struct stat info{};
        if(fd_<0||::fstat(fd_,&info)!=0){fail();return false;}
        size_=std::uint64_t(info.st_size);return true;
    }
    void fail(){failed_=true;buffer_.clear();if(fd_>=0)::close(fd_);fd_=-1;}
public:
    BoundedFile(std::filesystem::path path,std::uint64_t limit):path_(std::move(path)),limit_(limit){}
    BoundedFile(const BoundedFile&)=delete;BoundedFile& operator=(const BoundedFile&)=delete;
    ~BoundedFile(){close();}
    void line(std::string_view text){
        if(failed_)return;
        buffer_.append(text);buffer_.push_back('\n');
        if(buffer_.size()>=65536)flush();
    }
    void flush(){
        if(buffer_.empty()||!open())return;
        if(size_&&size_+buffer_.size()>limit_){
            ::close(fd_);fd_=-1;auto older=path_;older+=".1";
            if(::rename(path_.c_str(),older.c_str())!=0||!open()){fail();return;}
        }
        std::string_view rest=buffer_;
        while(!rest.empty()){
            const auto written=::write(fd_,rest.data(),rest.size());
            if(written<0&&errno==EINTR)continue;
            if(written<=0){fail();return;}
            rest.remove_prefix(std::size_t(written));size_+=std::uint64_t(written);
        }
        buffer_.clear();
    }
    void close(){flush();if(fd_>=0)::close(fd_);fd_=-1;}
    // A later switch-on tries again after the disk or folder has been repaired.
    void retry(){failed_=false;}
    bool failed()const{return failed_;}
};
class BotTrace final : public contracts::BotTracer {
    std::string bot_;std::size_t lines_;
    std::deque<std::string> recent_;
    BoundedFile live_,faults_;bool enabled_=false;
public:
    BotTrace(std::string bot,const BotTraceOptions& options):bot_(std::move(bot)),lines_(options.lines),
        live_(options.directory/(bot_+".trace.log"),options.bot_bytes/4),
        faults_(options.directory/(bot_+".fault.log"),options.bot_bytes/4){}
    const std::string& bot()const{return bot_;}
    bool enabled()const override{return enabled_;}
    bool wanted()const{return enabled_||lines_>0;}
    bool failed()const{return live_.failed()||faults_.failed();}
    void enable(bool on) override{
        if(on==enabled_)return;
        if(on){live_.retry();enabled_=true;add("trace","enabled");}
        else{add("trace","disabled");enabled_=false;live_.close();}
    }
    void add(std::string_view kind,std::string_view text) override{
        if(!wanted())return;
        std::string line=local_stamp();
        line.append(" ").append(kind).append(" ").append(text.substr(0,4096));
        for(char& c:line)if(static_cast<unsigned char>(c)<0x20)c=' ';
        if(enabled_)live_.line(line);
        if(!lines_)return;
        recent_.push_back(std::move(line));
        if(recent_.size()>lines_)recent_.pop_front();
    }
    void flush() override{live_.flush();}
    // Writes what led to the failure once; a second fault starts from new lines.
    void fault(std::string_view reason) override{
        add("fault",reason);live_.flush();
        if(recent_.empty())return;
        faults_.retry();faults_.line("=== "+local_stamp()+" bot="+bot_+" lines="+std::to_string(recent_.size()));
        for(const auto& line:recent_)faults_.line(line);
        faults_.close();recent_.clear();
    }
};
// The worker runs every bot on one thread, so "the bot being served now" is
// enough to attribute a line without passing a logger through each session.
inline thread_local BotTrace* current_bot=nullptr;
class BotScope {
    BotTrace* previous_;
public:
    explicit BotScope(BotTrace* trace):previous_(current_bot){current_bot=trace;}
    ~BotScope(){current_bot=previous_;}
    BotScope(const BotScope&)=delete;BotScope& operator=(const BotScope&)=delete;
};
template<class... Parts> void trace(std::string_view kind,const Parts&... parts){
    if(!current_bot||!current_bot->wanted())return;
    std::ostringstream text;(text<<...<<parts);current_bot->add(kind,text.view());
}
inline void trace_fault(std::string_view reason){if(current_bot)current_bot->fault(reason);}
class TraceBook {
    BotTraceOptions options_;
    std::map<std::string,std::unique_ptr<BotTrace>> bots_;
public:
    explicit TraceBook(BotTraceOptions options):options_(std::move(options)){}
    BotTrace* bot(const std::string& id){
        auto& entry=bots_[id];if(!entry)entry=std::make_unique<BotTrace>(id,options_);return entry.get();
    }
    void flush(){for(auto& [id,trace]:bots_)trace->flush();}
    void fault_all(std::string_view reason){for(auto& [id,trace]:bots_)trace->fault(reason);}
};
// Ends each finished log line with " at=<time>" and, while a bot is being
// served, " bot=<id>". A suffix keeps existing line prefixes parseable.
class LogStamp:public std::streambuf {
    std::ostream& stream_;std::streambuf* target_;std::string line_;
    void finish(){
        if(current_bot)current_bot->add("log",line_);
        line_.append(" at=").append(local_stamp());
        if(current_bot)line_.append(" bot=").append(current_bot->bot());
        line_.push_back('\n');
        target_->sputn(line_.data(),std::streamsize(line_.size()));line_.clear();
    }
protected:
    int_type overflow(int_type value)override{
        if(traits_type::eq_int_type(value,traits_type::eof()))return traits_type::not_eof(value);
        const char c=traits_type::to_char_type(value);
        if(c=='\n')finish();else line_.push_back(c);
        return value;
    }
    std::streamsize xsputn(const char* data,std::streamsize count)override{
        std::string_view rest(data,std::size_t(count));
        for(auto end=rest.find('\n');end!=rest.npos;end=rest.find('\n')){
            line_.append(rest.substr(0,end));finish();rest.remove_prefix(end+1);
        }
        line_.append(rest);return count;
    }
    int sync()override{return target_->pubsync();}
public:
    explicit LogStamp(std::ostream& stream):stream_(stream),target_(stream.rdbuf(this)){}
    ~LogStamp()override{if(!line_.empty())finish();target_->pubsync();stream_.rdbuf(target_);}
    LogStamp(const LogStamp&)=delete;LogStamp& operator=(const LogStamp&)=delete;
};
}
