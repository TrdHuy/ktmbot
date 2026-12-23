#pragma once
#include <curl/curl.h>
#include <ktmcore/session/sdk.hpp>
#include <ktmcore/session/access.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/serialization/layouts.hpp>
#include <openssl/evp.h>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <sstream>
#include <iomanip>
#include <vector>
#include <chrono>

namespace ktmbot::protocol {
namespace s=ktmcore::serialization;
namespace k=ktmcore::session;
struct AuthResult {std::string bot;std::uint64_t attempt=0;std::optional<k::Identity> identity;std::string error;};
class AsyncSdk {
public:
    struct Job {
        std::string bot,host,user,password,body,url;
        int port=23870,phase=0; // 0 register, 1 login, 2 verify
        bool register_first=false;
        std::uint64_t attempt=0;
        CURL* curl=nullptr;
        curl_slist* headers=nullptr;
        s::Bytes reply;
        std::string token;
        std::int64_t seconds=0;
    };
private:
    CURLM* multi_=nullptr;
    std::map<CURL*,std::unique_ptr<Job>> running_;
    std::vector<AuthResult> results_;
    std::size_t max_=16;
    static size_t write(char* p,size_t s,size_t n,void* user){
        auto* bytes=static_cast<s::Bytes*>(user);
        if(bytes->size()+s*n > 2*1024*1024)return 0;
        bytes->insert(bytes->end(),reinterpret_cast<std::uint8_t*>(p),reinterpret_cast<std::uint8_t*>(p)+s*n);
        return s*n;
    }
    static std::string urlencode(std::string_view value){
        CURL* h=curl_easy_init();if(!h)throw std::runtime_error("encode setup failed");
        auto* encoded=curl_easy_escape(h,value.data(),static_cast<int>(value.size()));
        if(!encoded){curl_easy_cleanup(h);throw std::runtime_error("URL encode failed");}
        std::string out=encoded;curl_free(encoded);curl_easy_cleanup(h);return out;
    }
    static std::string md5(const std::string& value){
        EVP_MD_CTX* ctx=EVP_MD_CTX_new();if(!ctx)throw std::runtime_error("crypto init failed");
        unsigned char out[32]{};unsigned n=0;
        if(EVP_DigestInit_ex(ctx,EVP_md5(),nullptr)!=1||EVP_DigestUpdate(ctx,value.data(),value.size())!=1||
           EVP_DigestFinal_ex(ctx,out,&n)!=1){EVP_MD_CTX_free(ctx);throw std::runtime_error("MD5 failed");}
        EVP_MD_CTX_free(ctx);std::ostringstream oss;for(unsigned i=0;i<n;++i)oss<<std::hex<<std::setfill('0')<<std::setw(2)<<unsigned(out[i]);return oss.str();
    }
    void schedule(std::unique_ptr<Job> job){
        auto* h=curl_easy_init();if(!h)throw std::runtime_error("curl setup failed");
        job->curl=h;job->reply.clear();job->headers=nullptr;
        auto& task=*job;
        std::string base="http://"+job->host+":"+std::to_string(job->port)+"/";
        if(task.phase==0){
            task.url=base+"RegisterSDK.aspx";
            task.body="UserName="+urlencode(task.user)+"&Password="+urlencode(task.password)+"&Email="+
                      urlencode(task.user+"@example.invalid")+"&PhoneNumber=0900000066";
            task.headers=curl_slist_append(task.headers,"Content-Type: application/x-www-form-urlencoded");
        }else if(task.phase==1){
            task.url=base+"LoginSDK.aspx";
            auto form=k::SdkLogin::form(urlencode(task.user),urlencode(task.password),md5(task.user+"KTM"+task.password));
            task.body.assign(form.begin(),form.end());
            task.headers=curl_slist_append(task.headers,"Content-Type: application/x-www-form-urlencoded");
        }else{
            task.url=base+"VerifyAccount.aspx";
            task.seconds=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            auto schema=s::build_schema({{"client_verify_siddata","text long text",{}}});
            if(!schema)throw std::runtime_error("verify schema missing");
            auto payload=s::encode_message(*schema,"client_verify_siddata",{
                {1,{task.token}},{2,{task.seconds}},{3,{md5("tmsk_mu_06"+std::to_string(task.seconds))}}});
            if(!payload)throw std::runtime_error("verify encoding failed");
            task.body.assign(payload->begin(),payload->end());
            task.headers=curl_slist_append(task.headers,"Content-Type: application/octet-stream");
        }
        curl_easy_setopt(h,CURLOPT_URL,task.url.c_str());
        curl_easy_setopt(h,CURLOPT_POST,1L);
        curl_easy_setopt(h,CURLOPT_POSTFIELDS,task.body.data());
        curl_easy_setopt(h,CURLOPT_POSTFIELDSIZE_LARGE,(curl_off_t)task.body.size());
        curl_easy_setopt(h,CURLOPT_HTTPHEADER,task.headers);
        curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,&write);
        curl_easy_setopt(h,CURLOPT_WRITEDATA,&task.reply);
        curl_easy_setopt(h,CURLOPT_TIMEOUT_MS,15000L);
        curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT_MS,5000L);
        curl_easy_setopt(h,CURLOPT_NOPROXY,"*");
        curl_easy_setopt(h,CURLOPT_PRIVATE,&task);
        if(curl_multi_add_handle(multi_,h)!=CURLM_OK)throw std::runtime_error("curl multi add failed");
        running_.emplace(h,std::move(job));
    }
    static const s::Value* field(const s::Object& fields,int n){for(const auto& [tag,v]:fields)if(tag==n)return &v;return nullptr;}
    static std::int64_t number(const s::Object& f,int n){auto v=field(f,n);if(!v)return -1;if(auto p=std::get_if<std::int64_t>(&v->data))return *p;return -1;}
    void finish(std::unique_ptr<Job> job,CURLcode result,long status){
        const auto bot=job->bot;const auto attempt=job->attempt;
        auto fail=[&](const std::string& reason){results_.push_back({bot,attempt,{},reason});};
        try{
            if(result!=CURLE_OK||status!=200){fail("SDK HTTP error "+std::to_string(result)+" status "+std::to_string(status));return;}
            auto decoded=s::decode_fields(job->reply);
            if(!decoded){fail("Malformed SDK response");return;}
            if(job->phase==0){
                // Account may already have been created before an earlier crash.
                // Login authenticates the supplied password and catches mismatch.
                job->phase=1;
            }else if(job->phase==1){
                auto login=k::login(*decoded,false);
                if(login.error!=k::AccessError::none){fail("SDK login rejected");return;}
                job->token=std::move(login.access);job->phase=2;
            }else{
                auto verify=k::verify(*decoded);
                if(verify.error!=k::AccessError::none||!verify.identity){fail("SDK verify rejected");return;}
                results_.push_back({job->bot,job->attempt,std::move(*verify.identity),""});
                return;
            }
            schedule(std::move(job));
        }catch(const std::exception& e){fail(e.what());}
    }
public:
    explicit AsyncSdk(std::size_t max_inflight=16):max_(max_inflight){
        multi_=curl_multi_init();if(!multi_)throw std::runtime_error("curl multi init failed");
    }
    ~AsyncSdk(){for(auto& [h,job]:running_){curl_multi_remove_handle(multi_,h);curl_easy_cleanup(h);curl_slist_free_all(job->headers);}curl_multi_cleanup(multi_);}
    [[nodiscard]] std::size_t pending()const{return running_.size();}
    bool start(std::string bot,std::string host,int port,std::string user,std::string password,bool reg,std::uint64_t attempt){
        if(running_.size()>=max_)return false;
        auto job=std::make_unique<Job>();
        job->bot=std::move(bot);job->host=std::move(host);job->port=port;job->user=std::move(user);job->password=std::move(password);job->register_first=reg;job->phase=reg?0:1;job->attempt=attempt;
        schedule(std::move(job));return true;
    }
    void poll(){
        int running=0;
        if(curl_multi_perform(multi_,&running)!=CURLM_OK)throw std::runtime_error("curl multi failed");
        int msgs=0;while(auto* m=curl_multi_info_read(multi_,&msgs)){
            if(m->msg!=CURLMSG_DONE)continue;
            CURL* easy=m->easy_handle;
            auto it=running_.find(easy);if(it==running_.end())continue;
            long status=0;curl_easy_getinfo(easy,CURLINFO_RESPONSE_CODE,&status);
            // Đọc kết quả trước khi dọn handle: m thuộc handle, hết hiệu lực sau curl_easy_cleanup.
            const CURLcode result=m->data.result;
            auto job=std::move(it->second);running_.erase(it);
            curl_multi_remove_handle(multi_,easy);curl_easy_cleanup(easy);curl_slist_free_all(job->headers);
            job->headers=nullptr;job->curl=nullptr;
            finish(std::move(job),result,status);
        }
    }
    std::vector<AuthResult> completed(){auto out=std::move(results_);results_.clear();return out;}
};
} // namespace ktmbot::protocol
