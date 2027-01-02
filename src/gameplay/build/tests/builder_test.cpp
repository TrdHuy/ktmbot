// make_builder theo contract B3 (AGENTS.md của module) với GameData giả, World của ktmcore và cổng giả:
// chọn phái hợp giới tính bằng pick cố định, loại phái không hợp; vật phẩm trước (160 rồi 50031 với lựa chọn 1 và
// 100 + phái), không có thì đi tới NPC (Mover) rồi 50004, 50006; chờ túi đủ ô trống; xác nhận bằng 50003 của đúng role;
// mất kết nối thì indeterminate, không gửi lại; cộng tiềm năng một gói 516 theo nhánh; cộng kỹ năng 45001. Mọi lựa
// chọn (build_*, potential_*, skill_auto) lấy từ config hành vi dựng bằng tests/behavior_fixture.hpp.
// Mã phái, NPC, vật phẩm ở đây chỉ là dữ liệu test, không phải danh sách duyệt tay.
#include "../contract/build.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace g=ktmbot::gameplay;
namespace b=ktmbot::gameplay::build;

static s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},
        {"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"g2_c_lua_item_dialog","int int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}},{"c2_g_lua_item_dialog","int int int int gift %text",{}},
        {"role_faction_changed","int int int",{}},{"cs_spr_use_goods","int *int",{}},
        {"c2_g_distribute_skill_point","int %int",{}}});
    if(!out)throw std::runtime_error("schema");
    return *out;
}
static c::FactionRoute route(int id,bool physical,std::array<int,4> w,std::vector<int> skills,std::string name){
    c::FactionRoute r;r.id=id;r.physical=physical;r.potential_weights=w;r.skills=std::move(skills);r.name=std::move(name);return r;
}
static c::NpcService npc_join(int npc,int map,int faction){
    c::NpcService s;s.kind=c::NpcServiceKind::join_faction;s.script=152;s.npc=npc;s.map=map;s.selections={1};s.faction=faction;s.free_slots=3;
    return s;
}
// Dữ liệu theo đúng hình config server: phái chỉ nam, chỉ nữ, mọi giới tính; mỗi phái hai nhánh.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    for(int m:{1,9,15,16})d->add_map(m);
    d->faction_list={{0,"Tân thủ",0,-1,{}},
        {1,"Thiếu Lâm",1,0,{route(1,true,{4,2,4,0},{10,11},"Đao Thiếu"),route(2,true,{4,2,4,0},{12},"Côn Thiếu")}},
        {5,"Nga My",3,1,{route(1,false,{0,0,5,5},{50},"Chưởng Nga"),route(2,false,{0,0,5,5},{51},"Kiếm Nga")}},
        {7,"Cái Bang",4,-1,{route(1,false,{0,0,5,5},{128,126},"Chưởng Cái"),route(2,true,{4,2,4,0},{129},"Bổng Cái")}}};
    d->joins={npc_join(3600,9,1),npc_join(6771,16,5),npc_join(3537,15,7)};
    d->npc_spots={{9,3600,{100,100}},{16,6771,{200,200}},{15,3537,{300,300}}};
    d->skill_list[128]={128,7,1,1,20,false,true};
    d->skill_list[126]={126,7,1,10,10,false,false};
    d->skill_list[10]={10,1,1,1,5,true,false};
    d->skill_list[11]={11,1,1,1,20,true,true};
    return d;
}
struct Bot {
    World w;MockMover mover;MockClicks clicks;std::vector<std::size_t> asked;std::size_t choice=0;
    std::unique_ptr<g::Builder> b;
    explicit Bot(std::shared_ptr<Data> d,bool with_clicks=false,int sex=0,const std::string& extra="",bool configured=true){
        w.schema=schema();w.receiver.context.active=true;
        w.bind(1,10,10,{},5,0);
        auto& role=w.receiver.world.character.role;role.set(3,sex);role.set(25,10);
        b=b::make_builder(d,{mover,with_clicks?&clicks:nullptr,[this](std::size_t n){asked.push_back(n);return choice;}});
        if(configured)b->set_behavior_config(cfg(extra));
        (void)w.tick(*b);   // nhịp đầu đọc role server báo
    }
    ktmcore::session::WorldEvent feed(int cmd,const s::Bytes& body){
        auto ev=w.receiver.world.receive({cmd,body},w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){b->observe({cmd,body},ev,io);return 0;});
        return ev;
    }
    void npc_dialog(I id,I actor,std::vector<I> choices,std::string text="Chưởng Môn"){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{std::string("lựa chọn")}});
        auto body=s::encode_message(w.schema,"g2_c_lua_npcdialog",{{1,{id}},{2,{actor}},{3,{text}},{4,{options}}});
        check(body.has_value(),"mã hóa 50005");feed(50005,*body);
    }
    void item_dialog(I id,I item,I db,std::vector<I> choices){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{std::string("lựa chọn")}});
        auto body=s::encode_message(w.schema,"g2_c_lua_item_dialog",{{1,{id}},{2,{item}},{3,{db}},{4,{std::string("Túi")}},{5,{options}}});
        check(body.has_value(),"mã hóa 50030");feed(50030,*body);
    }
    void faction_changed(I role,I faction){
        auto body=s::encode_message(w.schema,"role_faction_changed",{{1,{role}},{2,{faction}},{3,{I(0)}}});
        check(body.has_value(),"mã hóa 50003");feed(50003,*body);
    }
    I last_choice(const char* layout,int tag){
        auto row=s::decode_message(w.schema,layout,w.bodies.back());
        check(row.has_value(),"giải mã trả lời hộp thoại");
        for(auto& [k,v]:*row)if(k==tag)if(auto n=std::get_if<I>(&v.data))return *n;
        return 0;
    }
    void stand(int map,int x,int y){auto& r=w.receiver.world.character.role;r.set(12,map);r.set(13,x);r.set(14,y);}
    void resident(I actor,I code,I x,I y){
        w.receiver.world.population.residents[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{2,{code}},{5,{x}},{6,{y}}});
    }
    void bag(std::vector<s::Object> rows){(void)w.receiver.world.goods.storage.replace(0,std::move(rows));}
};
static s::Object item_row(I db,I item){return {{1,{db}},{2,{item}},{3,{I(-1)}},{9,{I(1)}}};}

// Nam: phái chỉ nữ bị loại, pick nhận đúng số phái hợp; NPC Chưởng Môn qua Mover, 50004, 50006, xác nhận 50003.
static void npc_path(){
    Bot bot(data());
    check(!bot.b->join_faction({5,0,"test"})&&bot.b->status().reason.find("không hợp")!=std::string::npos,"nam không vào được phái chỉ nữ");
    bot.choice=1;
    check(bot.b->join_faction({0,0,"nhiệm vụ 136"}),"nhận việc vào phái");
    check(bot.asked==std::vector<std::size_t>{2},"pick chọn trong 2 phái hợp nam (Thiếu Lâm, Cái Bang)");
    check(bot.b->status().reason.find("Cái Bang (ngẫu nhiên 2/2)")!=std::string::npos,"lý do nêu phái và lần chọn: "+bot.b->status().reason);
    check(!bot.b->join_faction({0,0,"lần hai"}),"đang vào phái thì từ chối việc mới");
    bot.w.tick(*bot.b);
    check(bot.mover.goals.size()==1&&bot.mover.goals[0].map==15&&bot.mover.goals[0].at.x==300,"giao Mover tới NPC Chưởng Môn của phái đã chọn");
    check(bot.w.sent.empty(),"đang đi thì không gửi gói");
    // Tới nơi nhưng túi thiếu ô trống: chờ, không gửi.
    bot.stand(15,310,300);bot.resident(900,3537,300,300);
    bot.w.receiver.world.character.role.set(25,3);bot.bag({item_row(1,20)});
    for(int i=0;i<3;++i)bot.w.tick(*bot.b);
    check(bot.w.sent.empty()&&bot.b->status().reason.find("túi cần 3 ô trống")!=std::string::npos,"chờ túi đủ 3 ô trống: "+bot.b->status().reason);
    bot.bag({});
    // Mover còn ý định dở (chờ đối chiếu di chuyển sau đăng nhập lại): để Mover xong trước, không ghi ý định mới.
    bot.mover.busy=true;const int before=bot.mover.ticks;
    bot.w.tick(*bot.b);
    check(bot.w.sent.empty()&&bot.w.intents.empty()&&bot.mover.ticks==before+1,"Mover còn việc dở thì builder tick Mover, không gửi");
    bot.mover.busy=false;
    // Kho bận lúc ghi ý định (#275): không gửi, không coi là đang chờ server; nhịp sau ghi lại và làm như thường.
    bot.w.store_busy=true;bool threw=false;
    try{bot.w.tick(*bot.b);}catch(const c::StoreBusy&){threw=true;}
    check(threw&&bot.w.sent.empty()&&bot.w.intents.empty()&&!bot.b->status().busy,"kho bận: chưa gửi, chưa chờ gì");
    bot.w.store_busy=false;
    bot.w.tick(*bot.b);
    check(bot.w.sent==std::vector<int>{50004}&&bot.w.intents==std::vector<std::string>{"build.join_faction"},"bấm NPC 50004 sau khi ghi ý định");
    check(bot.b->status().busy,"giữa hội thoại thì bận");
    bot.npc_dialog(4,900,{-1,-2});
    bot.w.tick(*bot.b);
    check(bot.w.sent.back()==50006&&bot.last_choice("c2_g_lua_npcdialog",3)==-1,"chọn lựa chọn 1 của Lua (-1 trên dây)");
    bot.faction_changed(999,7);
    check(bot.b->faction()==0,"50003 của role khác không tính");
    bot.faction_changed(17,7);
    check(bot.w.tick(*bot.b)==c::TickResult::done&&bot.b->faction()==7,"50003 đúng role thì xong");
    check(bot.w.outcomes.back()==c::RequestPhase::confirmed,"ý định đóng confirmed");
}

// Kho bận lúc ghi ý định rồi phiên kết thúc (#275): không đóng một ý định chưa từng có trong nhật ký.
static void busy_then_closed(){
    Bot bot(data());bot.choice=1;
    check(bot.b->join_faction({0,0,"test"}),"nhận việc vào phái");
    bot.w.tick(*bot.b);check(bot.mover.goals.size()==1,"giao Mover");
    bot.stand(15,310,300);bot.resident(900,3537,300,300);bot.bag({});
    bot.w.store_busy=true;bool threw=false;
    for(int i=0;i<3&&!threw;++i)try{bot.w.tick(*bot.b);}catch(const c::StoreBusy&){threw=true;}
    check(threw,"tới bước ghi ý định");
    bot.w.with([&](c::GameIo& io){bot.b->interrupted(io.finish);return 0;});
    check(bot.w.outcomes.empty(),"không có ý định nào để đóng");
}

// Nữ: chỉ thấy phái hợp nữ.
static void female(){
    Bot bot(data(),false,1);
    bot.choice=0;
    check(bot.b->join_faction({0,0,"test"})&&bot.asked==std::vector<std::size_t>{2},"nữ: 2 phái hợp (Nga My, Cái Bang)");
    check(bot.b->status().reason.find("Nga My")!=std::string::npos,"nữ: pick 0 là Nga My");
    check(!Bot(data(),false,1).b->join_faction({1,0,"test"}),"nữ không vào được phái chỉ nam");
    auto none=data();none->joins.clear();
    Bot empty(none);
    check(!empty.b->join_faction({0,0,"test"})&&empty.b->status().reason.find("đã xét 4 phái")!=std::string::npos,"không có dịch vụ thì nêu số phái đã xét");
}

// Túi Tân Thủ trong túi: dùng vật phẩm trước (160), chọn 1 rồi 100 + phái (50031), không cần đi.
static void item_path(){
    auto d=data();
    c::NpcService bag;bag.kind=c::NpcServiceKind::join_faction;bag.script=200095;bag.item=781;bag.selections={1};bag.faction_selection_base=100;
    d->joins.push_back(bag);
    Bot bot(d,true);
    bot.bag({item_row(55,781)});bot.w.tick(*bot.b);
    bot.choice=1;
    check(bot.b->join_faction({0,0,"test"})&&bot.asked.back()==2,"có túi: vẫn chỉ các phái hợp nam (Thiếu Lâm, Cái Bang)");
    bot.w.tick(*bot.b);
    check(bot.w.sent==std::vector<int>{160}&&bot.clicks.notes==1&&bot.mover.goals.empty(),"dùng vật phẩm 160 theo nhịp click chung, không đi");
    bot.item_dialog(5,781,55,{-1,-2});
    bot.w.tick(*bot.b);
    check(bot.w.sent.back()==50031&&bot.last_choice("c2_g_lua_item_dialog",4)==-1,"chọn 1 trong hộp thoại vật phẩm");
    bot.item_dialog(6,781,55,{-101,-105,-107});
    bot.w.tick(*bot.b,100);
    check(bot.w.sent.size()==2,"chờ nhịp hội thoại của server trước lựa chọn kế");
    bot.w.tick(*bot.b);
    check(bot.w.sent.back()==50031&&bot.last_choice("c2_g_lua_item_dialog",4)==-107,"chọn 100 + phái (Cái Bang 7)");
    bot.faction_changed(17,7);
    check(bot.w.tick(*bot.b)==c::TickResult::done,"50003 xong");
}

// Mất kết nối giữa hội thoại (contract luôn ở trong game): indeterminate, không gửi lại; bộ não này không có phiên sau,
// nên bỏ việc vào phái (bật lại bot là bộ não mới).
static void disconnect(){
    Bot bot(data());
    bot.stand(15,300,300);bot.resident(900,3537,300,300);
    check(bot.b->join_faction({7,0,"test"}),"phái chỉ định hợp giới tính");
    bot.w.tick(*bot.b);
    check(bot.w.sent==std::vector<int>{50004},"đứng cạnh NPC thì bấm ngay");
    std::vector<c::RequestPhase> phases;
    bot.b->interrupted([&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){phases.push_back(o.phase);return true;});
    check(phases==std::vector<c::RequestPhase>{c::RequestPhase::indeterminate},"ý định đóng indeterminate");
    bot.w.tick(*bot.b);
    check(bot.w.sent.size()==1&&!bot.b->status().busy,"không gửi lại, không chờ phiên mới để đối chiếu");
    check(bot.b->status().reason.find("phiên kết thúc")!=std::string::npos,"lý do: phiên kết thúc giữa lúc vào phái");
}

// KiemTheMobile#283: server im lặng tới hết giờ (mở hộp thoại, hoặc sau khi trả lời) thì đóng rejected và làm lại từ bấm NPC, không dừng.
static void silent(){
    Bot bot(data());
    bot.stand(15,300,300);bot.resident(900,3537,300,300);
    check(bot.b->join_faction({7,0,"test"}),"nhận việc");
    bot.w.tick(*bot.b);check(bot.w.sent==std::vector<int>{50004},"bấm NPC");
    check(bot.w.tick(*bot.b,60000)==c::TickResult::working&&bot.w.outcomes.back()==c::RequestPhase::rejected&&!bot.b->status().busy,"không mở hộp thoại: đóng, không dừng");
    bot.w.tick(*bot.b);check(bot.w.sent==std::vector<int>{50004,50004},"bấm lại");
    bot.npc_dialog(4,900,{-1,-2});bot.w.tick(*bot.b);check(bot.w.sent.back()==50006,"trả lời hộp thoại");
    check(bot.w.tick(*bot.b,60000)==c::TickResult::working,"không có 50003, không hộp thoại: không dừng");
    const auto count=bot.w.sent.size();
    bot.w.tick(*bot.b);check(bot.w.sent.size()==count,"lần im lặng thứ hai: nghỉ thêm một reply_ms");
    bot.faction_changed(17,7);
    check(bot.w.tick(*bot.b,60000)==c::TickResult::done&&bot.w.sent.size()==count,"50003 tới muộn: xong, không vào phái lần hai");
}

// Hộp thoại trả về mà không có 50003: failed với nội dung hộp thoại, và giữ failed để quest không chờ mãi.
static void rejected(){
    Bot bot(data());
    bot.stand(15,300,300);bot.resident(900,3537,300,300);
    check(bot.b->join_faction({7,0,"test"}),"nhận việc");
    bot.w.tick(*bot.b);bot.npc_dialog(4,900,{-1,-2});bot.w.tick(*bot.b);
    bot.npc_dialog(8,900,{},"hãy sắp xếp 3 ô trống");
    auto r=bot.w.tick(*bot.b,5000);
    check(r==c::TickResult::failed&&bot.b->status().reason.find("3 ô trống")!=std::string::npos,"failed kèm nội dung hộp thoại");
    check(bot.w.tick(*bot.b)==c::TickResult::failed,"giữ failed tới khi nhận việc mới");
    check(bot.w.outcomes.back()==c::RequestPhase::rejected,"ý định đóng rejected");
}

// Đã vào phái: hỏi 50001, một gói 516 đúng split_potential của nhánh, rồi 45001 theo plan_skill_points.
static void points(){
    // Contract trang-bi-theo-cap (cổng sẵn sàng): points_pending.
    auto pending=[](Bot& x){return x.w.with([&](c::GameIo& io){return x.b->points_pending(io);});};
    Bot bot(data());
    bot.w.bind(1,10,10,{},10,7);   // role_id 17: 17 % 2 = 1 -> nhánh thứ hai (Bổng Cái, ngoại công)
    bot.w.tick(*bot.b);
    check(bot.w.sent==std::vector<int>{50001},"chưa biết điểm còn lại thì hỏi server");
    check(pending(bot),"points_pending: chưa biết điểm tiềm năng còn lại thì coi là còn");
    ktmcore::session::WorldEvent ev;
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(10)}}}}}};
    bot.w.with([&](c::GameIo& io){bot.b->observe({50001,{}},ev,io);return 0;});
    bot.w.tick(*bot.b);
    check(bot.w.sent.back()==516&&bot.w.intents.back()=="build.potential","gửi một gói 516");
    // CSPropAddPoint: role, Sức mạnh, Nội công, Thân pháp, Ngoại công; nhánh ngoại công 4/2/4/0 -> 4, 0, 2, 4.
    check(bot.w.bodies.back()==s::Bytes{8,17,16,4,32,2,40,4},"516 theo trọng số nhánh ngoại công, không cộng Nội công");
    check(bot.b->status().busy,"chờ xác nhận 516 thì bận");
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(0)}}}}}};
    bot.w.with([&](c::GameIo& io){bot.b->observe({50001,{}},ev,io);return 0;});
    ktmcore::session::WorldEvent ack;ack.profile.allocated=true;
    bot.w.with([&](c::GameIo& io){bot.b->observe({516,{}},ack,io);return 0;});
    bot.w.tick(*bot.b);
    check(bot.w.outcomes.back()==c::RequestPhase::confirmed,"516 xác nhận bằng 1:role và điểm còn lại giảm đúng");
    check(!pending(bot),"points_pending: hết điểm tiềm năng, không có điểm kỹ năng thì false");
    // 516 hết giờ chờ (KiemTheMobile#277): cấp này không gửi nữa, kể cả khi trả lời tới muộn; lên cấp thì hỏi lại 50001 trước.
    Bot late(data());
    late.w.bind(1,10,10,{},10,7);late.w.tick(*late.b);
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(10)}}}}}};
    late.w.with([&](c::GameIo& io){late.b->observe({50001,{}},ev,io);return 0;});
    late.w.tick(*late.b);
    check(late.w.sent.back()==516,"gửi 516");
    late.w.tick(*late.b,60000);
    check(late.w.outcomes.back()==c::RequestPhase::indeterminate,"hết giờ thì đóng chưa rõ");
    const auto count=late.w.sent.size();
    late.w.with([&](c::GameIo& io){late.b->observe({516,{}},ack,io);return 0;});
    late.w.tick(*late.b);late.w.tick(*late.b);
    check(late.w.sent.size()==count,"cùng cấp: không gửi lại");
    late.w.receiver.world.character.role.set(5,11);late.w.tick(*late.b);
    check(late.w.sent.size()==count+1&&late.w.sent.back()==50001,"lên cấp: hỏi lại điểm còn trước khi cộng");
    Bot off(data(),false,0,R"("potential_auto":false,"skill_auto":false)");
    off.w.bind(1,10,10,{},10,7);off.w.tick(*off.b);
    check(!pending(off),"points_pending: potential_auto, skill_auto tắt thì false");

    // Nhánh nội công chỉ định: Ngoại công và Nội công chia đều.
    Bot inner(data());
    inner.w.bind(15,300,300,{},10,0);inner.w.receiver.world.character.role.set(25,10);inner.w.tick(*inner.b);
    inner.stand(15,300,300);inner.resident(900,3537,300,300);
    check(inner.b->join_faction({7,1,"test"})&&inner.b->status().reason.find("Chưởng Cái (nội công)")!=std::string::npos,"nhánh chỉ định");
    inner.w.tick(*inner.b);inner.faction_changed(17,7);inner.w.tick(*inner.b);
    inner.w.tick(*inner.b);
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(10)}}}}}};
    inner.w.with([&](c::GameIo& io){inner.b->observe({50001,{}},ev,io);return 0;});
    inner.w.tick(*inner.b);
    check(inner.w.sent.back()==516&&inner.w.bodies.back()==s::Bytes{8,17,24,5,40,5},"nhánh nội công: chỉ Nội công và Ngoại công 5:5");
    ktmcore::session::WorldEvent no;no.profile.allocated=false;
    inner.w.with([&](c::GameIo& io){inner.b->observe({516,{}},no,io);return 0;});
    inner.w.tick(*inner.b);
    const auto sent=inner.w.sent.size();
    // Điểm kỹ năng: role có danh sách kỹ năng và điểm còn lại.
    auto& role=inner.w.receiver.world.character.role;
    std::erase_if(role.fields,[](const auto& p){return p.first==28;});
    role.fields.push_back({28,{s::List{s::Value{s::Object{{2,{I(128)}},{3,{I(0)}}}},s::Value{s::Object{{2,{I(126)}},{3,{I(0)}}}}}}});
    role.set(49,12);
    inner.w.tick(*inner.b);
    check(inner.w.sent.size()==sent+1&&inner.w.sent.back()==45001&&inner.w.intents.back()=="build.skills","516 bị từ chối thì không gửi lại; cộng kỹ năng 45001");
    auto row=s::decode_message(inner.w.schema,"c2_g_distribute_skill_point",inner.w.bodies.back());
    check(row&&row->size()==2,"45001 giải mã được");
    s::Object expect{{128,{I(10)}},{126,{I(1)}}};
    check(std::get<I>((*row)[0].second.data)==1&&std::get<s::Object>((*row)[1].second.data)==expect,"nhánh 1, 128 +10 (trần cấp 10), 126 +1");
}

// Ca 175 ngày 24/12/2026 (ktt1995a11, ktt933feb1 vừa vào phái ở cấp 12): đang chờ server xác nhận cộng kỹ năng (45001)
// thì báo cáo thuộc tính 50001 về có 110 điểm tiềm năng; builder cũ xin ý định build.potential ngay ở mỗi nhịp và nhật ký
// (một ý định dở mỗi bot) từ chối liên tục ("build.potential: nhật ký từ chối ý định"). Giờ đợi 45001 xong mới cộng.
static void one_intent_at_a_time(){
    Bot bot(data(),false,0,R"("build_branch":1)");
    bot.w.journal=true;
    bot.w.bind(1,10,10,{},12,7);
    auto& role=bot.w.receiver.world.character.role;
    std::erase_if(role.fields,[](const auto& p){return p.first==28;});
    role.fields.push_back({28,{s::List{s::Value{s::Object{{2,{I(128)}},{3,{I(0)}}}},s::Value{s::Object{{2,{I(126)}},{3,{I(0)}}}}}}});
    role.set(49,3);
    // Chưa biết điểm tiềm năng: hỏi 50001 (không phải ý định); cùng lúc có điểm kỹ năng thì cộng kỹ năng.
    for(int i=0;i<3&&bot.w.intents.empty();++i)bot.w.tick(*bot.b);
    check(bot.w.intents==std::vector<std::string>{"build.skills"}&&bot.w.sent.back()==45001,"cộng kỹ năng 45001 trước");
    ktmcore::session::WorldEvent ev;
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(110)}}}}}};
    bot.w.with([&](c::GameIo& io){bot.b->observe({50001,{}},ev,io);return 0;});
    for(int i=0;i<5;++i)check(bot.w.tick(*bot.b,30)==c::TickResult::working,"đang chờ 45001 thì bận");
    check(bot.w.refused.empty(),"đang chờ 45001 thì không xin ý định cộng tiềm năng (nhật ký không từ chối lần nào)");
    check(bot.w.intents.size()==1&&bot.w.sent.back()==45001,"chưa gửi 516 khi 45001 chưa xác nhận");
    // Server xác nhận kỹ năng (45000 với cấp mới) rồi mới cộng tiềm năng.
    std::erase_if(role.fields,[](const auto& p){return p.first==28;});
    role.fields.push_back({28,{s::List{s::Value{s::Object{{2,{I(128)}},{3,{I(3)}}}},s::Value{s::Object{{2,{I(126)}},{3,{I(0)}}}}}}});
    role.set(49,0);
    bot.w.with([&](c::GameIo& io){bot.b->observe({45000,{}},{},io);return 0;});
    for(int i=0;i<4&&bot.w.intents.size()<2;++i)bot.w.tick(*bot.b);
    check(bot.w.outcomes.size()==1&&bot.w.outcomes.back()==c::RequestPhase::confirmed,"45001 xác nhận");
    check(bot.w.intents.size()==2&&bot.w.intents.back()=="build.potential"&&bot.w.sent.back()==516,"xong 45001 thì cộng tiềm năng 516");
    check(bot.w.refused.empty(),"không có ý định nào bị nhật ký từ chối");
}

// KiemTheMobile#504: nhân vật 200080 (server ghi nhánh 1), người quản lý đặt build_branch 2. Cộng 45001 theo nhánh 2 thì server
// ngắt kết nối. Nhánh server đã ghi thắng; chưa ghi (0) thì mới theo build_branch.
static void server_branch_wins(){
    const auto send=[](int recorded){
        auto d=data();
        d->skill_list[129]={129,7,2,1,20,false,true};
        Bot bot(d,false,0,R"("potential_auto":false,"build_branch":1)");
        bot.w.bind(1,10,10,{},12,7);
        auto& role=bot.w.receiver.world.character.role;
        role.set(45,recorded);
        std::erase_if(role.fields,[](const auto& p){return p.first==28;});
        s::List rows;
        for(int id:{128,126,129})
            rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(0)}}}});
        role.fields.push_back({28,{rows}});
        role.set(49,3);
        for(int i=0;i<4;++i)bot.w.tick(*bot.b);
        std::int64_t branch=0;
        for(std::size_t i=0;i<bot.w.sent.size();++i)if(bot.w.sent[i]==45001)
            if(auto row=s::decode_message(bot.w.schema,"c2_g_distribute_skill_point",bot.w.bodies[i]))branch=std::get<I>((*row)[0].second.data);
        return branch;
    };
    check(send(0)==1,"server chưa ghi nhánh: theo build_branch 1");
    check(send(2)==2,"server ghi nhánh 2: không cộng theo build_branch 1");
}

// Chưa nhận config hành vi: không nhận việc, tick failed với lý do, không gửi gì.
static void unconfigured(){
    Bot bot(data(),false,0,"",false);
    check(!bot.b->join_faction({7,0,"test"})&&bot.b->status().reason.find("set_behavior_config")!=std::string::npos,"chưa có config thì từ chối");
    check(bot.w.tick(*bot.b)==c::TickResult::failed&&bot.w.sent.empty(),"chưa có config thì tick failed");
}

// build_faction, build_branch: chỉ định phái, nhánh khi người gọi để 0; không hợp thì báo lý do, không tự đổi.
static void chosen(){
    Bot bot(data(),false,0,R"("build_faction":7,"build_branch":1)");
    check(bot.b->join_faction({0,0,"nhiệm vụ 136"})&&bot.asked.empty(),"build_faction 7: không bốc ngẫu nhiên");
    check(bot.b->status().reason.find("Cái Bang (chỉ định), nhánh Chưởng Cái")!=std::string::npos,"phái, nhánh chỉ định: "+bot.b->status().reason);
    Bot girl(data(),false,0,R"("build_faction":5)");
    check(!girl.b->join_faction({0,0,"x"})&&girl.b->status().reason.find("không hợp")!=std::string::npos,"build_faction phái chỉ nữ cho nam: từ chối");
    Bot wrong(data(),false,0,R"("build_faction":7,"build_branch":3)");
    check(!wrong.b->join_faction({0,0,"x"})&&wrong.b->status().reason.find("không có nhánh 3")!=std::string::npos,"nhánh không có: từ chối");
    Bot caller(data(),false,0,R"("build_faction":7)");
    check(caller.b->join_faction({1,0,"x"})&&caller.b->status().reason.find("Thiếu Lâm")!=std::string::npos,"FactionGoal khác 0 đi trước config");
}

// build_join_via: npc_only bỏ vật phẩm trong túi, đi tới NPC; item_only không có vật phẩm thì không vào được.
static void join_via(){
    auto d=data();
    c::NpcService bag;bag.kind=c::NpcServiceKind::join_faction;bag.script=200095;bag.item=781;bag.selections={1};bag.faction_selection_base=100;
    d->joins.push_back(bag);
    Bot npc(d,true,0,R"("build_join_via":"npc_only","build_faction":7)");
    npc.bag({item_row(55,781)});npc.w.tick(*npc.b);
    check(npc.b->join_faction({0,0,"x"}),"npc_only: nhận việc");
    npc.w.tick(*npc.b);
    check(npc.w.sent.empty()&&npc.mover.goals.size()==1&&npc.mover.goals[0].map==15,"npc_only: không dùng túi, đi tới NPC");
    Bot item(d,true,0,R"("build_join_via":"item_only")");
    check(!item.b->join_faction({0,0,"x"}),"item_only, túi không có vật phẩm: không vào được");
    Bot both(d,true,0,R"("build_join_via":"item_only","build_faction":7)");
    both.bag({item_row(55,781)});both.w.tick(*both.b);
    check(both.b->join_faction({0,0,"x"}),"item_only có vật phẩm: nhận");
    both.w.tick(*both.b);
    check(both.w.sent==std::vector<int>{160}&&both.mover.goals.empty(),"item_only: dùng vật phẩm 160");
}

// Gói 516 đầu tiên của nhân vật Cái Bang cấp 10 có 10 điểm tiềm năng, với config extra.
static s::Bytes potential(const std::string& extra,bool* sent=nullptr){
    Bot bot(data(),false,0,extra);
    bot.w.bind(1,10,10,{},10,7);
    bot.w.tick(*bot.b);
    ktmcore::session::WorldEvent ev;
    ev.profile.row=s::Object{{1,{s::Object{{1,{I(10)}}}}}};
    bot.w.with([&](c::GameIo& io){bot.b->observe({50001,{}},ev,io);return 0;});
    bot.w.tick(*bot.b);
    const bool ok=!bot.w.sent.empty()&&bot.w.sent.back()==516;
    if(sent)*sent=ok;
    return ok?bot.w.bodies.back():s::Bytes{};
}
// potential_auto, potential_mode, potential_single, potential_manual_*, build_branch_auto.
static void potential_modes(){
    // CSPropAddPoint: role, Sức mạnh (2), Nội công (3), Thân pháp (4), Ngoại công (5); ô 0 không lên dây.
    check(potential(R"("potential_mode":"weights")")==s::Bytes{8,17,16,4,32,2,40,4},"weights: theo trọng số nhánh 4/2/4/0");
    check(potential(R"("potential_mode":"single","potential_single":"route_main")")==s::Bytes{8,17,16,10},"single route_main: dồn vào Sức mạnh");
    check(potential(R"("potential_mode":"single","potential_single":"energy")")==s::Bytes{8,17,24,10},"single energy: dồn vào Nội công");
    check(potential(R"("potential_mode":"manual","potential_manual_strength":1,"potential_manual_dexterity":0,)"
                    R"("potential_manual_stamina":0,"potential_manual_energy":1)")==s::Bytes{8,17,16,5,24,5},"manual 1:0:0:1");
    bool sent=true;(void)potential(R"("potential_auto":false)",&sent);
    check(!sent,"potential_auto tắt: không gửi 516");
    check(potential(R"("build_branch_auto":"magic")")==s::Bytes{8,17,24,5,40,5},"build_branch_auto magic: nhánh nội công Chưởng Cái");
    check(potential(R"("build_branch_auto":"physical")")==s::Bytes{8,17,16,4,32,2,40,4},"build_branch_auto physical: Bổng Cái");
}

// Gói 45001 đầu tiên: nhân vật cấp 10 của faction (nhánh 1), kỹ năng skills cấp 0, points điểm.
static std::optional<s::Object> skill_points(const std::string& extra,int faction,std::vector<I> skills,I points,I lent=0){
    Bot bot(data(),false,0,R"("potential_auto":false,"build_branch":1,)"+extra);
    bot.w.bind(1,10,10,{},10,faction);
    auto& role=bot.w.receiver.world.character.role;
    std::erase_if(role.fields,[](const auto& p){return p.first==28;});
    s::List list;for(auto id:skills)list.push_back(s::Value{s::Object{{2,{id}},{3,{lent}},{9,{lent}}}});
    role.fields.push_back({28,{list}});role.set(49,points);
    bot.w.tick(*bot.b);
    if(bot.w.sent.empty()||bot.w.sent.back()!=45001)return std::nullopt;
    auto row=s::decode_message(bot.w.schema,"c2_g_distribute_skill_point",bot.w.bodies.back());
    check(row&&row->size()==2,"45001 giải mã được");
    return std::get<s::Object>((*row)[1].second.data);
}
// skill_auto, build_skill_order.
static void skill_orders(){
    check(skill_points(R"("build_skill_order":"route_order")",7,{128,126},12)==s::Object{{128,{I(10)}},{126,{I(1)}}},"route_order: 128 rồi 126");
    check(skill_points(R"("build_skill_order":"highest_level_first")",7,{128,126},12)==s::Object{{126,{I(1)}},{128,{I(10)}}},
          "highest_level_first: 126 (yêu cầu cấp 10) trước");
    check(skill_points(R"("build_skill_order":"route_order")",1,{10,11},6)==s::Object{{10,{I(5)}},{11,{I(1)}}},"route_order: 10 rồi 11");
    check(skill_points(R"("build_skill_order":"attack_first")",1,{10,11},6)==s::Object{{11,{I(6)}}},"attack_first: kỹ năng sát thương 11 trước");
    check(!skill_points(R"("skill_auto":false)",7,{128,126},12),"skill_auto tắt: không gửi 45001");
    // skill_points (KiemTheMobile#340): chỉ định trước, không vượt cấp đã đặt, dư thì theo build_skill_order.
    check(skill_points(R"("build_skill_order":"attack_first","skill_points":["10:3"])",1,{10,11},6)==s::Object{{10,{I(3)}},{11,{I(3)}}},
          "skill_points: 10 tới cấp 3 trước rồi mới tới 11");
    check(skill_points(R"("build_skill_order":"route_order","skill_points":["11:2","10:1"])",1,{10,11},6)==s::Object{{11,{I(2)}},{10,{I(1)}}},
          "skill_points: đúng thứ tự khóa, còn dư điểm cũng không cộng quá cấp đã đặt");
    check(!skill_points(R"("skill_points":["10:0","11:0"])",1,{10,11},6),"mọi chiêu đặt cấp 0: để dành điểm, không gửi 45001");
    check(!skill_points(R"("skill_auto":false,"skill_points":["10:3"])",1,{10,11},6),"skill_auto tắt thì skill_points cũng không cộng");
}

// Thiên Võ Đường (KiemTheMobile#517): thứ tự bộ thử ổn định dù Builder chưa được tick; điểm đã học không tính phần cho mượn.
static void trial(){
    Bot bot(data());
    const std::vector<g::FactionPick> all{{1,1},{1,2},{7,1},{7,2}};
    bot.choice=1;
    const auto rank=[&]{return bot.w.with([&](c::GameIo& io){return bot.b->rank(all,io);});};
    check(rank().front().faction==7&&rank().size()==4,"theo nguồn chọn của Ports");
    const auto own=[&](I role){
        MockMover m;MockClicks clicks;auto b=g::build::make_builder(data(),{m,&clicks,{}});b->set_behavior_config(fixture::behavior("{}"));
        World w;w.bind(1,10,10,{},1,0);w.receiver.world.character.role.set(1,role);
        return w.with([&](c::GameIo& io){const auto first=b->rank(all,io);for(int i=0;i<20;++i)check(b->rank(all,io)==first,"hỏi lại vẫn thứ tự cũ");return first;});
    };
    std::set<int> leads;for(I role=17;role<60;++role){check(own(role)==own(role),"vào lại game vẫn thứ tự cũ");leads.insert(own(role).front().faction);}
    check(leads==std::set<int>{1,7},"nhân vật khác nhau thì phái khác nhau");
    check(skill_points(R"("build_skill_order":"route_order","skill_points":["10:3"])",1,{10,11},6,2)==s::Object{{10,{I(3)}},{11,{I(3)}}},
          "cấp đang mượn không tính là đã học");
}

int main(){try{
    npc_path();busy_then_closed();female();item_path();disconnect();silent();rejected();points();
    unconfigured();chosen();join_via();potential_modes();skill_orders();one_intent_at_a_time();server_branch_wins();trial();
    std::cout<<"gameplay-build=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-build=FAIL "<<e.what()<<"\n";return 1;}}
