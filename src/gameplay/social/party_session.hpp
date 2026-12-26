#pragma once
#include "core_adapter.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>

namespace ktmbot::worker {
namespace so=ktmbot::social;
struct PartyResources {
    so::Policy policy;
    std::map<int,so::MapPermissions> maps;
    std::string greeting,reply,release_signal,source_sha;
    static std::shared_ptr<const PartyResources> load(const std::filesystem::path& dir){
        auto r=std::make_shared<PartyResources>();
        std::ifstream in(dir/"party.txt");int map,create,invite,join,leave,capacity;
        if(!(in>>r->source_sha>>r->policy.action_timeout_ms>>r->policy.chat_cooldown_ms>>
            r->policy.max_chat_bytes>>r->policy.max_incoming_bytes>>r->policy.max_chat_rules>>r->policy.follow_distance)||
           r->source_sha.size()!=64||!r->policy.valid()||r->policy.action_timeout_ms>60000||
           r->policy.chat_cooldown_ms<500||r->policy.max_chat_bytes>512||r->policy.max_incoming_bytes>2048||
           r->policy.max_chat_rules>8)throw std::invalid_argument("invalid social policy");
        r->policy.chat=r->policy.party_create=r->policy.party_invite=r->policy.party_join=true;
        r->policy.allowed_chat_channels={int(so::Channel::team)};
        while(in>>map>>create>>invite>>join>>leave>>capacity){
            if(map<=0||r->maps.contains(map)||capacity<=0||capacity>64||
               create<0||create>1||invite<0||invite>1||join<0||join>1||leave<0||leave>1)
                throw std::invalid_argument("invalid map party permissions");
            r->maps[map]={bool(create),bool(invite),bool(join),bool(leave),std::size_t(capacity)};
        }
        if(!in.eof()||r->maps.empty())throw std::invalid_argument("party map index missing");
        std::ifstream text(dir/"chat.txt");std::getline(text,r->greeting);std::getline(text,r->reply);
        if(!so::detail::safe_text(r->greeting,r->policy.max_chat_bytes)||
           !so::detail::safe_text(r->reply,r->policy.max_chat_bytes)||r->greeting==r->reply)
            throw std::invalid_argument("invalid chat rules");
        // Optional isolated QA goal completion signal; not a permission to
        // leave arbitrary live groups or to infer that a real activity ended.
        if(std::filesystem::exists(dir/"party-leave.txt")){
            std::ifstream leave(dir/"party-leave.txt");
            std::getline(leave,r->release_signal);std::string extra;
            if(!so::detail::safe_text(r->release_signal,r->policy.max_chat_bytes)||
               r->release_signal==r->greeting||r->release_signal==r->reply||std::getline(leave,extra))
                throw std::invalid_argument("invalid QA party release policy");
            r->policy.party_leave=true;
        }
        return r;
    }
};
struct PartyConfig {
    std::shared_ptr<const PartyResources> resources;
    std::string mode,partner;
};
// Experimental isolated-world social lane, separate from the goal scheduler.
// Both members are real sessions; peer IDs and invite serials come from packets.
class PartySession {
    std::optional<so::Engine> engine_;
    std::optional<so::Action> pending_;
    std::optional<so::Invite> invite_;
    std::optional<so::IncomingChat> incoming_;
    std::int64_t peer_=0;
    std::uint64_t sequence_=0,team_revision_=0,sent_revision_=0,next_=0;
    bool failed_=false,done_=false,hello_sent_=false,reply_sent_=false;
    bool joined_proof_=false,release_sent_=false;
    std::int64_t proof_team_=-1;
    std::uint64_t release_revision_=0;
    std::string mode_,partner_;
    void fail(const char* why){failed_=true;std::cout<<"b6-party=FAIL reason="<<why<<"\n"<<std::flush;}
public:
    bool failed()const{return failed_;}
    bool done()const{return done_;}
    void bind(const PartyConfig& cfg){
        invite_.reset();incoming_.reset();peer_=0;team_revision_=0;
        if(!engine_) {
            mode_=cfg.mode;partner_=cfg.partner;
            engine_.emplace(cfg.resources->policy,std::vector<so::ChatRule>{
                {so::Channel::team,cfg.resources->greeting,cfg.resources->reply}});
        }
    }
    void observe(const PartyConfig& cfg,const ktmcore::serialization::Frame& frame,
                 ktmcore::session::World& world,const ktmcore::serialization::Schema& schema){
        if(frame.command>=50016&&frame.command<=50027){
            if(auto update=world.team.snapshot()){
                ++team_revision_;
                if(update->invitation&&update->invitation->name==cfg.partner)
                    invite_=so::Invite{update->invitation->team,update->invitation->sender,update->invitation->serial};
            }
        }
        if(frame.command==159){
            auto chat=so::read_inbound_chat(frame,schema);
            if(chat&&chat->channel==so::Channel::team&&chat->sender==cfg.partner&&
               chat->message.size()<=cfg.resources->policy.max_incoming_bytes)incoming_=std::move(*chat);
        }
    }
    void interrupted(const contracts::FinishIntent& finish){
        if(pending_&&finish)(void)finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
            pending_->request.session,"party receipt lost; no replay",false);
        if(!done_)fail("party connection interrupted; reconcile before new actions");
    }
    void tick(const PartyConfig& cfg,const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,
              const contracts::StartIntent& start,const contracts::FinishIntent& finish,const ktmcore::session::Send& send){
        if(failed_||done_||!engine_||!budget.can_dispatch(view)||!start||!finish)return;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const auto map=cfg.resources->maps.find(int(role.number(12)));
        if(map==cfg.resources->maps.end()||role.number(16)<=0)return;
        auto team=so::read_party(world);
        if(pending_){
            auto outcome=engine_->reconcile_party(*pending_,view,team,team_revision_>sent_revision_);
            if(outcome.phase==contracts::RequestPhase::confirmed){
                const bool leaving=pending_->kind==so::ActionKind::party_leave;
                const auto name=leaving?"leave":pending_->kind==so::ActionKind::party_create?"create":pending_->kind==so::ActionKind::party_invite?"invite":"accept";
                auto receipt="server team="+std::to_string(team.id)+";leader="+std::to_string(team.leader)+
                    ";members="+std::to_string(team.members.size())+";target="+std::to_string(pending_->target);
                if(!finish(outcome,view.session,receipt,false)){fail("party journal confirmation refused");return;}
                std::cout<<"b6-party-step=CONFIRMED role="<<view.session.role_id<<" kind="<<name
                         <<" team="<<team.id<<" members="<<team.members.size()<<"\n"<<std::flush;
                pending_.reset();next_=now+cfg.resources->policy.chat_cooldown_ms;
                if(leaving){
                    done_=true;
                    std::cout<<"b6-party-leave=PASS role="<<view.session.role_id<<" peer="<<peer_
                             <<" old_team="<<proof_team_<<" team="<<team.id<<" members="<<team.members.size()
                             <<" mode=join\n"<<std::flush;
                }
            }else if(now>=pending_->request.deadline_monotonic_ms){
                (void)finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},view.session,
                    "party postcondition timeout; no replay",false);fail("party receipt timeout");
            }
            return;
        }
        if(now<next_)return;
        // Use only protocol-observed peers, never BotStore role IDs as a
        // substitute for presence on GameServer.
        auto discover=[&](const auto& peers){
            for(const auto& [id,p]:peers)
                if(p&&p->text(2)==partner_&&p->number(12)==role.number(12))return id;
            return std::int64_t{0};
        };
        if(auto id=discover(world.character.peers))peer_=id;
        else if(auto id=discover(world.character.bots))peer_=id;
        if(!peer_&&invite_)peer_=invite_->sender;
        if(!peer_)return;
        const bool joined=team.id>=0&&team.has(view.session.role_id)&&team.has(peer_);
        const auto intent=[&]{return std::string("party-")+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_);};
        // A leader must observe the real roster change after its completion
        // signal. The follower's send or local state is insufficient.
        if(mode_=="lead"&&release_sent_&&team_revision_>release_revision_&&!team.has(peer_)&&
           (team.id<0||(team.id==proof_team_&&team.leader==view.session.role_id&&team.has(view.session.role_id)))){
            done_=true;
            std::cout<<"b6-party-leave=PASS role="<<view.session.role_id<<" peer="<<peer_
                     <<" old_team="<<proof_team_<<" team="<<team.id<<" members="<<team.members.size()
                     <<" mode=lead\n"<<std::flush;
            return;
        }
        so::Decision decision;
        if(joined&&joined_proof_&&!cfg.resources->release_signal.empty()){
            const ktmcore::session::Outgoing outgoing{schema,view.session.role_id,true};
            if(team.id!=proof_team_||!engine_->commitment().active()||team.leader!=(mode_=="lead"?view.session.role_id:peer_)){
                fail("party changed before goal release");return;
            }
            if(mode_=="lead"){
                if(!release_sent_){
                    auto packet=outgoing.chat(role.text(2),"",cfg.resources->release_signal,int(so::Channel::team));
                    if(!packet||!send(packet->command,packet->body)){fail("QA completion signal send failed");return;}
                    release_sent_=true;release_revision_=team_revision_;
                    std::cout<<"b6-party-goal=RELEASE_SIGNAL role="<<view.session.role_id<<" team="<<team.id<<"\n"<<std::flush;
                }
                return;
            }
            // Before release, prove the policy blocks an early departure.
            auto early=engine_->party(budget,view,team,map->second,so::ActionKind::party_leave,0,team.id,now,"early-leave-probe");
            if(early){fail("active commitment permitted early leave");return;}
            if(!incoming_||incoming_->message!=cfg.resources->release_signal)return;
            incoming_.reset();
            std::cout<<"b6-party-commitment=DENIED_EARLY_LEAVE role="<<view.session.role_id<<" team="<<team.id<<"\n"<<std::flush;
            if(!engine_->release_commitment(team.id)){fail("QA goal owner release failed");return;}
            decision=engine_->party(budget,view,team,map->second,so::ActionKind::party_leave,0,team.id,now,intent());
            if(!decision){fail("released party leave denied");return;}
        }else if(joined){
            if(!engine_->commitment().active()&&!engine_->commit(team,view.session.role_id,"configured cooperative party")){
                fail("team commitment rejected");return;
            }
            const ktmcore::session::Outgoing outgoing{schema,view.session.role_id,true};
            if(mode_=="lead"){
                if(!hello_sent_){
                    auto packet=outgoing.chat(role.text(2),"",cfg.resources->greeting,int(so::Channel::team));
                    if(!packet||!send(packet->command,packet->body)){fail("team greeting send failed");return;}
                    hello_sent_=true;next_=now+cfg.resources->policy.chat_cooldown_ms;
                    std::cout<<"b6-chat=GREETING role="<<view.session.role_id<<" team="<<team.id<<"\n"<<std::flush;
                }else if(incoming_&&incoming_->message==cfg.resources->reply){
                    done_=true;
                }
            }else if(!reply_sent_&&incoming_){
                auto decision=engine_->chat(budget,view,*incoming_,role.text(2),team,role.number(8)>0,
                    role.number(6)>0,role.number(5),now,intent());
                incoming_.reset();
                if(decision){
                    auto packet=so::encode_chat(*decision.action,outgoing,role.text(2));
                    if(!packet||!send(packet->command,packet->body)){fail("rule-based chat send failed");return;}
                    reply_sent_=true;done_=true;
                    std::cout<<"b6-chat=REPLY role="<<view.session.role_id<<" team="<<team.id<<"\n"<<std::flush;
                }
            }
            if(done_){
                joined_proof_=true;proof_team_=team.id;incoming_.reset();
                std::cout<<"b6-party=PASS role="<<view.session.role_id<<" peer="<<peer_
                   <<" team="<<team.id<<" leader="<<team.leader<<" mode="<<mode_<<" members="<<team.members.size()
                   <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
                if(!cfg.resources->release_signal.empty()){
                    done_=false;next_=now+cfg.resources->policy.chat_cooldown_ms;
                }
            }
            return;
        }else if(joined_proof_){
            fail("party changed without confirmed goal completion");return;
        }else if(mode_=="lead"&&team.id<0)
            decision=engine_->party(budget,view,team,map->second,so::ActionKind::party_create,0,-1,now,intent());
        else if(mode_=="lead"&&team.leader==view.session.role_id)
            decision=engine_->party(budget,view,team,map->second,so::ActionKind::party_invite,peer_,team.id,now,intent());
        else if(mode_=="join"&&invite_&&invite_->sender==peer_&&team.id<0)
            decision=engine_->party(budget,view,team,map->second,so::ActionKind::party_accept,peer_,invite_->team,now,intent(),invite_);
        else return;
        if(!decision)return;
        auto packet=so::encode_party(*decision.action,world);
        if(!packet){fail("core refused party packet");return;}
        auto request=decision.action->request;
        // Every group membership mutation is durably admitted before send.
        if(!start(request,"team="+std::to_string(team.id)+";peer="+std::to_string(peer_)+
                   ";mode="+mode_)){fail("party journal admission refused");return;}
        pending_=std::move(*decision.action);sent_revision_=team_revision_;
        if(!send(packet->command,packet->body)){
            (void)finish({request,contracts::RequestPhase::indeterminate,false,false},view.session,"party send ambiguous",false);
            fail("party send failed");return;
        }
        std::cout<<"b6-party-step=QUEUED role="<<view.session.role_id<<" peer="<<peer_
                 <<" command="<<packet->command<<"\n"<<std::flush;
    }
};
}
