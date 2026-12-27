#pragma once
// Đọc trường protobuf đã giải mã (ktmcore Object). Bản riêng của combat để không include module anh em.
#include <ktmcore/serialization/message.hpp>
#include <cstdint>
#include <variant>

namespace ktmbot::gameplay::combat::wire {
using Object=ktmcore::serialization::Object;
using List=ktmcore::serialization::List;
template<class T> const T* get(const Object& object,int key){
    for(const auto& [tag,value]:object)if(tag==key)return std::get_if<T>(&value.data);
    return nullptr;
}
inline std::int64_t number(const Object& o,int key,std::int64_t fallback=0){
    if(auto n=get<std::int64_t>(o,key))return *n;return fallback;
}
} // namespace ktmbot::gameplay::combat::wire
