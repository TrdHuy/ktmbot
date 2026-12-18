#pragma once
#include <ktmcore/serialization/framing.hpp>
#include <deque>
#include <cstddef>
#include <stdexcept>
#include <cstdint>
#include <string>
#include <optional>

namespace ktmbot::protocol {
// All inbound packets are retained until delivered to an observer. Explicit
// failure on overload is preferable to silently dropping a gameplay event.
class Dispatcher {
    std::deque<ktmcore::serialization::Frame> frames_;
    std::size_t bytes_=0;
    const std::size_t max_frames_, max_bytes_;
    std::uint64_t received_=0,delivered_=0;
public:
    explicit Dispatcher(std::size_t max_frames=512,std::size_t max_bytes=4*1024*1024)
        :max_frames_(max_frames),max_bytes_(max_bytes){}
    void push(const ktmcore::serialization::Frame& frame){
        if(frames_.size()>=max_frames_||frame.body.size()>max_bytes_-std::min(bytes_,max_bytes_))
            throw std::runtime_error("inbound queue limit exceeded (no silent drop)");
        bytes_+=frame.body.size();frames_.push_back(frame);++received_;
    }
    template<class Observer> void drain(Observer&& observe){
        while(!frames_.empty()){
            auto f=std::move(frames_.front());frames_.pop_front();bytes_-=f.body.size();
            observe(f);++delivered_;
        }
    }
    void clear(){frames_.clear();bytes_=0;}
    [[nodiscard]] std::size_t size()const{return frames_.size();}
    [[nodiscard]] std::uint64_t received()const{return received_;}
    [[nodiscard]] std::uint64_t delivered()const{return delivered_;}
};
// Only one request may be in flight on a legacy GameServer connection. The
// command ID is the existing wire correlation key; reconnect replaces epoch.
class RequestTracker {
public:
    enum class Status {none,waiting,acknowledged,indeterminate,timed_out};
private:
    int expected_=0;std::uint64_t deadline_=0,epoch_=0;
    bool side_effect_=false;
    Status status_=Status::none;
public:
    void expect(int command,std::uint64_t epoch,std::uint64_t now,std::uint64_t timeout,bool side_effect){
        if(status_==Status::waiting)throw std::runtime_error("overlapping protocol request");
        expected_=command;epoch_=epoch;deadline_=now+timeout;side_effect_=side_effect;
        status_=Status::waiting;
    }
    bool observe(int command,std::uint64_t epoch){
        if(status_!=Status::waiting||epoch!=epoch_||expected_!=command)return false;
        status_=Status::acknowledged;return true;
    }
    void disconnect(){
        if(status_==Status::waiting)status_=side_effect_?Status::indeterminate:Status::timed_out;
    }
    void timeout(std::uint64_t now){if(status_==Status::waiting&&now>=deadline_)status_=side_effect_?Status::indeterminate:Status::timed_out;}
    [[nodiscard]] Status status()const{return status_;}
    [[nodiscard]] int command()const{return expected_;}
    void clear(){if(status_==Status::waiting)throw std::runtime_error("cannot clear pending request");status_=Status::none;}
};
} // namespace ktmbot::protocol
