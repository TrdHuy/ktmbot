#pragma once
// Game activities the operator can switch on and rank per bot. Survival (food,
// potion, revive) is a reflex of the bot, never an activity, so it has no rank.
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::contracts {
struct Activity {
    std::string_view id;
    bool implemented;            // the worker can play it; others only hold a rank
};
// Default rank, highest first. The dashboard keeps the same list (a test compares them).
// Contract B5: army (Nghĩa Quân) chơi được qua quest::make_army; bật bằng khóa activity_army của config hành vi.
// Contract Hải Tặc: pirate chơi được qua quest::make_pirate; bật bằng khóa activity_pirate.
// KiemTheMobile#387: xoyo (Tiêu Dao Cốc) chơi được qua activities::make_xoyo; bật bằng khóa activity_xoyo.
// KiemTheMobile#389: you_long (Du Long Các) chơi được qua activities::make_you_long; bật bằng khóa activity_you_long.
// KiemTheMobile#392: mi_jing (Bí Cảnh) chơi được qua activities::make_mi_jing; bật bằng khóa activity_mi_jing.
// KiemTheMobile#394: bai_hu_tang (Bạch Hổ Đường) chơi được qua activities::make_bai_hu_tang; bật bằng khóa activity_bai_hu_tang.
// KiemTheMobile#395: family_fuben (Vượt ải gia tộc) chơi được qua activities::make_family_fuben; bật bằng khóa activity_family_fuben.
// KiemTheMobile#396: military_camp (Quân doanh) chơi được qua activities::make_military_camp; bật bằng khóa activity_military_camp.
// KiemTheMobile#398: guild_war (Tranh đoạt lãnh thổ) chơi được qua activities::make_guild_war; bật bằng khóa activity_guild_war.
// KiemTheMobile#388: firm (Thương Hội) chơi được qua quest::make_firm; bật bằng khóa activity_firm.
inline constexpr std::array activities{
    Activity{"main_quest",true},Activity{"army",true},Activity{"pirate",true},Activity{"firm",true},
    Activity{"bai_hu_tang",true},Activity{"military_camp",true},Activity{"xoyo",true},Activity{"song_jin",true},
    Activity{"you_long",true},Activity{"mi_jing",true},Activity{"emperor_tomb",true},Activity{"faction_battle",true},Activity{"lantern",true},
    Activity{"family_fuben",true},Activity{"guild_war",true}};
// KiemTheMobile#298: hoạt động "train" (đánh quái lấy kinh nghiệm và bạc khóa) luôn đứng cuối, sau mọi hoạt động trong activity_order, nên không
// nằm trong danh mục xếp hạng và người vận hành không kéo nó lên trên được. Bật bằng khóa activity_train; cách train ở
// src/gameplay/activities/AGENTS.md (KiemTheMobile#331).
inline constexpr Activity fallback_activity{"train",true};
// KiemTheMobile#468: hoạt động "help" (đi giúp người nhờ qua chat) đứng ngay trước "train", cũng không nằm trong danh mục xếp hạng: chỉ đi giúp khi không còn việc
// nào của mình. Bật bằng khóa help_go; luật ở src/gameplay/activities/AGENTS.md. Đã cài đặt.
inline constexpr Activity help_activity{"help",true};
// KiemTheMobile#517: chuỗi người mới Thiên Võ Đường. Đang ở trong chuỗi thì là việc duy nhất, nên không nằm trong danh mục xếp hạng. Bật bằng khóa activity_dojo.
inline constexpr Activity opening_activity{"dojo",false};

// "a,b,c": known activities, each at most once.
inline bool parse_activity_order(const std::string& value,std::vector<std::string>& out){
    out.clear();std::string id;
    for(const char c:value+','){
        if(c!=','){id.push_back(c);continue;}
        if(std::none_of(activities.begin(),activities.end(),[&](const auto& a){return a.id==id;})||
           std::find(out.begin(),out.end(),id)!=out.end()){out.clear();return false;}
        out.push_back(std::move(id));id.clear();
    }
    return true;
}
// Thứ tự và bật/tắt hoạt động đọc từ config hành vi (activity_order, activity_<id>; config/README.md), không từ bảng
// settings. parse_activity_order còn cho persistence kiểm dòng settings cũ tới khi behavior-migrate dọn bảng.
} // namespace ktmbot::contracts
