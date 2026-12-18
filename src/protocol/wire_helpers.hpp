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
inline ser::Bytes inflate(const ser::Bytes& data){
    if(data.size()<2 || data[0]!=0x78)return data;
    z_stream stream{};
    require_z(inflateInit(&stream)==Z_OK,"zlib inflateInit failed");
    stream.next_in=const_cast<Bytef*>(data.data());stream.avail_in=static_cast<uInt>(data.size());
    ser::Bytes out;out.reserve(data.size()*3);
    std::uint8_t buffer[65536];int r=Z_OK;
    while(r==Z_OK){
        stream.next_out=buffer;stream.avail_out=sizeof buffer;
        r=::inflate(&stream,Z_NO_FLUSH);
        out.insert(out.end(),buffer,buffer+(sizeof buffer-stream.avail_out));
        require_z(out.size()<=4*1024*1024,"decompress exceeded 4MiB");
    }
    inflateEnd(&stream);
    require_z(r==Z_STREAM_END,"invalid zlib role payload");
    return out;
}

} // namespace ktmbot::protocol
