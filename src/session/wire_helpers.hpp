#pragma once
// Shared platform-independent helpers for ktmcore protocol glue. Both the
// initial login QA harness and the real nonblocking worker use these functions.
#include <ktmcore/serialization/framing.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/serialization/layouts.hpp>
#include <optional>
#include <cstdint>
#include <string>
#include <string_view>
#include <chrono>
#include <stdexcept>
#include <variant>
#include <zlib.h>
#include <span>
#include <limits>

namespace ktmbot::protocol {
inline void require_z(bool ok,const char* why){ if(!ok) throw std::runtime_error(why); }
namespace ser = ktmcore::serialization;
inline ser::Bytes bytes(std::string_view s){ return {s.begin(),s.end()}; }
inline std::optional<ser::Object> fields(const ser::Bytes& buffer){ return ser::decode_fields(buffer); }
inline const ser::Value* get(const ser::Object& fields,int tag){
    for(const auto& [id,value]:fields) if(id==tag)return &value;
    return nullptr;
}
inline std::optional<std::int64_t> num(const ser::Object& fields,int tag){
    auto* v=get(fields,tag);
    if(!v)return {};
    if(auto* i=std::get_if<std::int64_t>(&v->data))return *i;
    return {};
}
inline std::optional<std::string> str(const ser::Object& fields,int tag){
    auto* v=get(fields,tag);
    if(!v)return {};
    if(auto* b=std::get_if<ser::Bytes>(&v->data)) return std::string(b->begin(),b->end());
    if(auto* s=std::get_if<std::string>(&v->data)) return *s;
    return {};
}
inline std::int64_t wall_ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
inline std::uint64_t ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline std::int64_t dotnet_ticks(){
    auto epoch_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return epoch_ms*10000 + 621355968000000000LL;
}
inline std::optional<ser::Bytes> inflate_bounded(std::span<const std::uint8_t> data,std::size_t limit){
    if(data.empty()||data.size()>std::numeric_limits<uInt>::max()||limit==0)return {};
    z_stream stream{};
    if(inflateInit(&stream)!=Z_OK)return {};
    struct Cleanup {z_stream& stream;~Cleanup(){inflateEnd(&stream);}} cleanup{stream};
    stream.next_in=const_cast<Bytef*>(data.data());stream.avail_in=static_cast<uInt>(data.size());
    ser::Bytes out;
    std::uint8_t buffer[65536];int r=Z_OK;
    while(r==Z_OK){
        stream.next_out=buffer;stream.avail_out=sizeof buffer;
        r=::inflate(&stream,Z_NO_FLUSH);
        const auto produced=sizeof buffer-stream.avail_out;
        if(produced>limit-out.size())return {};
        out.insert(out.end(),buffer,buffer+produced);
    }
    if(r!=Z_STREAM_END||stream.avail_in!=0)return {};
    return out;
}
inline ser::Bytes inflate(const ser::Bytes& data){
    if(data.size()<3||data[0]!=0x78||(data[0]*256+data[1])%31!=0)return data;
    auto out=inflate_bounded(data,4*1024*1024);
    if(!out)throw std::runtime_error("invalid or oversized zlib role payload");
    return std::move(*out);
}

} // namespace ktmbot::protocol
