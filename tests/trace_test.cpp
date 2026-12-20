#include "../src/observability/trace.hpp"
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
namespace obs=ktmbot::observability;namespace fs=std::filesystem;
static void req(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::string read(const fs::path& p){std::ifstream f(p);std::ostringstream s;s<<f.rdbuf();return s.str();}
static std::size_t count(const std::string& text,const std::string& part){
    std::size_t n=0;for(auto at=text.find(part);at!=text.npos;at=text.find(part,at+part.size()))++n;return n;}
int main(){
    const auto root=fs::temp_directory_path()/("ktmbot-trace-"+std::to_string(getpid()));
    try{
        const auto dir=root/"trace";
        {
            obs::TraceBook book({dir,5,4096});auto* a=book.bot("a");auto* b=book.bot("b");
            obs::trace("x","no bot is being served");
            {obs::BotScope one(a);for(int i=0;i<9;++i)obs::trace("step","a",i);
             {obs::BotScope two(b);obs::trace("step","b0");}
             obs::trace("step","multi\nline");}
            book.flush();req(!fs::exists(dir),"switch off and healthy writes nothing");
            a->fault("boom");
            const auto text=read(dir/"a.fault.log");
            req(count(text,"step a")==3&&text.find("step a8")!=text.npos&&text.find("fault boom")!=text.npos,"fault keeps only the newest lines");
            req(text.find("b0")==text.npos&&!fs::exists(dir/"b.fault.log"),"bots do not mix");
            req(text.find("multi line")!=text.npos,"one event stays on one line");
            req((fs::status(dir/"a.fault.log").permissions()&fs::perms(0777))==fs::perms(0600)&&
                (fs::status(dir).permissions()&fs::perms(0777))==fs::perms(0700),"private files");
            {obs::BotScope one(a);obs::trace("step","later");}
            a->fault("again");req(count(read(dir/"a.fault.log"),"step a8")==1,"second fault does not repeat old lines");

            b->enable(true);{obs::BotScope two(b);obs::trace("step","seen");}
            b->enable(false);{obs::BotScope two(b);obs::trace("step","hidden");}
            book.flush();const auto live=read(dir/"b.trace.log");
            req(live.find("step seen")!=live.npos&&live.find("hidden")==live.npos&&live.find("b0")==live.npos,"only the switched-on period is written");
            b->enable(true);{obs::BotScope two(b);for(int i=0;i<500;++i){obs::trace("fill",std::string(50,'x'),i);b->flush();}}
            std::uintmax_t total=0;for(const auto& f:fs::directory_iterator(dir))if(f.path().filename().string()[0]=='b')total+=f.file_size();
            req(total<=4096&&read(dir/"b.trace.log").find("x499")!=std::string::npos,"disk ceiling with newest lines kept");
            fs::create_directories(root);std::ofstream(root/"file")<<"x";
            obs::TraceBook broken({root/"file"/"sub",5,4096});auto* c=broken.bot("c");c->enable(true);
            {obs::BotScope three(c);obs::trace("step","c");}broken.flush();req(c->failed(),"unwritable folder is reported, not thrown");
        }
        {
            std::ostringstream sink;obs::TraceBook book({dir,5,4096});
            {obs::LogStamp stamp(sink);obs::BotScope one(book.bot("a"));sink<<"main-step=QUEUED task="<<117<<"\n"<<std::flush;sink<<"tail";}
            req(std::regex_match(sink.str(),std::regex("main-step=QUEUED task=117 at=\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\d\\.\\d{3}[+-]\\d{4} bot=a\ntail at=\\S+\n")),"log lines carry time and bot");
            sink<<"plain\n";req(sink.str().ends_with("\nplain\n"),"stream restored");
        }
        fs::remove_all(root);std::cout<<"trace-test=PASS\n";return 0;
    }catch(const std::exception& e){fs::remove_all(root);std::cerr<<"trace-test=FAIL "<<e.what()<<"\n";return 1;}
}
