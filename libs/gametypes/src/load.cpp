// Đọc config server thành contracts::GameData. Mọi thứ trong config đều được nạp, không lọc theo danh sách.
#include "contract/gamedata.hpp"
#include "item_use.hpp"
#include "lua.hpp"
#include "travel.hpp"
#include "xml.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace ktmbot::gamedata {
namespace {

namespace fs = std::filesystem;
using contracts::AttackSkill;
using contracts::EquipValueTable;
using contracts::ItemDef;
using contracts::LifeSkillDef;
using contracts::RecipeDef;
using contracts::RevivePoint;
using contracts::FactionDef;
using contracts::FactionRoute;
using contracts::Gate;
using contracts::MapInfo;
using contracts::MonsterSpawn;
using contracts::NpcService;
using contracts::NpcServiceKind;
using contracts::NpcSpot;
using contracts::QuestDef;
using contracts::QuestTarget;
using contracts::ShopOffer;
using contracts::SkillDef;
using xml::Element;

// Giới hạn để config hỏng không làm cạn bộ nhớ.
constexpr std::uintmax_t max_file = 32 * 1024 * 1024;
constexpr std::size_t max_maps = 10'000;
constexpr int max_extent = 81'920;
constexpr int cell_size = 20;

[[noreturn]] void fail(const std::string& reason) { throw std::runtime_error(reason); }

class Data final : public contracts::GameData {
public:
    std::string sha;
    std::map<int, MapInfo> maps;
    std::multimap<int, NpcSpot> npc_spots;
    std::vector<Gate> all_gates;
    std::map<int, std::vector<MonsterSpawn>> monsters;
    std::map<int, int> seeks;
    std::optional<AttackSkill> attack;
    std::map<int, QuestDef> quests;
    std::vector<int> chain;
    std::vector<FactionDef> faction_list;
    std::map<int, SkillDef> skill_defs;
    std::vector<NpcService> service_list;
    std::map<int, ItemDef> item_defs;
    std::map<int, std::vector<ShopOffer>> offer_map;   // ItemID -> món bán, đã sắp
    EquipValueTable value_table;
    std::vector<LifeSkillDef> life_skill_list;
    std::vector<RecipeDef> recipe_list;
    std::vector<RevivePoint> revive_list;
    std::vector<contracts::GrowPointDef> grow_list;   // theo map tăng dần rồi thứ tự trong GrowPoints.xml
    contracts::EnergyDrop energy;                     // EliteEnergyDrop.xml
    std::optional<contracts::XoyoDef> xoyo_def;       // KT_CopyScenes/XoYo.xml và NPC ghi danh

    std::vector<contracts::SongJinDef> song_jin_defs;  // KT_Battle/Battle_SongJin_*.xml, cửa và NPC điền từ script, npcs.xml
    std::map<int, std::map<int, contracts::SongJinGate>> camp_gates;   // map -> phe -> cổng có Camp trong teleports.xml

    const std::string& source_sha() const override { return sha; }
    std::vector<contracts::SongJinDef> song_jin() const override { return song_jin_defs; }
    std::optional<contracts::FactionBattleDef> faction_battle_def;   // KT_Battle/Faction_Battle.xml, cửa điền từ script
    std::optional<contracts::FactionBattleDef> faction_battle() const override { return faction_battle_def; }
    std::optional<contracts::GuildWarDef> guild_war_def;   // KT_Battle/GuildWarConfig.xml, Quan Lãnh Thổ điền từ script
    std::optional<contracts::GuildWarDef> guild_war() const override { return guild_war_def; }
    std::optional<contracts::LanternDef> lantern_def;   // KT_GameEvents/KnowledgeChallenge.xml và giờ mở
    std::optional<contracts::LanternDef> lantern() const override { return lantern_def; }
    std::optional<contracts::EmperorTombDef> emperor_tomb_def;   // KT_GameEvents/EmperorTomb.xml, giờ ở KT_Activity/Activity.xml, NPC vào và ra ở script Lua
    struct TombNpc { int npc = 0, script = 0; contracts::Point at; };
    std::vector<TombNpc> tomb_npcs;      // NPC trong tầng: chỉ có ở EmperorTomb.xml, không ở npcs.xml
    std::optional<contracts::EmperorTombDef> emperor_tomb() const override { return emperor_tomb_def; }
    std::optional<contracts::FamilyFubenDef> family_fuben_def;   // KT_CopyScenes/FamilyFuBen.xml và NPC mở phó bản
    std::optional<contracts::FamilyFubenDef> family_fuben() const override { return family_fuben_def; }
    std::optional<contracts::MilitaryCampDef> military_camp_def;   // KT_CopyScenes/MilitaryCamp.xml và NPC mở phó bản
    struct CampNpc { std::size_t event = 0; int npc = 0, script = 0; contracts::Point at; int out = 0; };   // NPC trong phó bản; out: OutMapID
    std::vector<CampNpc> camp_npcs;
    std::optional<contracts::MilitaryCampDef> military_camp() const override { return military_camp_def; }
    std::optional<contracts::FirmDef> firm_def;                  // KT_Task/FirmTask.xml
    std::map<int, std::vector<int>> item_droppers, item_boxes;   // chỉ món phải nộp của Thương Hội
    std::optional<contracts::FirmDef> firm() const override { return firm_def; }
    std::vector<int> droppers(int item) const override { const auto it = item_droppers.find(item); return it == item_droppers.end() ? std::vector<int>{} : it->second; }
    std::vector<int> boxes_with(int item) const override { const auto it = item_boxes.find(item); return it == item_boxes.end() ? std::vector<int>{} : it->second; }
    contracts::EnergyDrop energy_drop() const override { return energy; }
    std::optional<contracts::XoyoDef> xoyo() const override { return xoyo_def; }
    std::optional<contracts::MiJingDef> mi_jing_def;  // KT_CopyScenes/MiJing.xml và NPC mở phụ bản
    std::optional<contracts::MiJingDef> mi_jing() const override { return mi_jing_def; }
    std::optional<contracts::DojoDef> dojo_def;       // KT_Activity/Dojo.xml
    std::optional<contracts::DojoDef> dojo() const override { return dojo_def; }
    std::optional<contracts::BaiHuDef> bai_hu_def;    // KT_GameEvents/BaiHuTang.xml, giờ ở KT_Activity/Activity.xml, cửa ở script Lua
    std::optional<contracts::BaiHuDef> bai_hu_tang() const override { return bai_hu_def; }
    std::optional<contracts::YouLongDef> you_long_def;   // KT_CopyScenes/YouLong.xml và NPC mở nó
    std::optional<contracts::YouLongDef> you_long() const override { return you_long_def; }
    const MapInfo* map(int id) const override {
        const auto it = maps.find(id);
        return it == maps.end() ? nullptr : &it->second;
    }
    std::vector<NpcSpot> npcs(int npc) const override {
        std::vector<NpcSpot> out;
        for (auto [it, end] = npc_spots.equal_range(npc); it != end; ++it) out.push_back(it->second);
        return out;
    }
    const std::vector<Gate>& gates() const override { return all_gates; }
    std::vector<MonsterSpawn> spawns(int monster) const override {
        const auto it = monsters.find(monster);
        return it == monsters.end() ? std::vector<MonsterSpawn>{} : it->second;
    }
    std::optional<int> seek_range(int monster) const override {
        const auto it = seeks.find(monster);
        return it == seeks.end() ? std::nullopt : std::optional(it->second);
    }
    const AttackSkill* basic_attack() const override { return attack ? &*attack : nullptr; }
    std::vector<ShopOffer> offers(int item) const override {
        const auto it = offer_map.find(item);
        return it == offer_map.end() ? std::vector<ShopOffer>{} : it->second;
    }
    const QuestDef* quest(int id) const override {
        const auto it = quests.find(id);
        return it == quests.end() ? nullptr : &it->second;
    }
    std::vector<int> main_line() const override { return chain; }
    // Contract B5: mọi nhiệm vụ có TaskClass = kind, ID tăng dần (thứ tự của bảng quests).
    std::vector<int> quests_of_kind(int kind) const override {
        std::vector<int> out;
        for (const auto& [id, q] : quests) if (q.kind == kind) out.push_back(id);
        return out;
    }
    std::vector<FactionDef> factions() const override { return faction_list; }
    const SkillDef* skill(int id) const override {
        const auto it = skill_defs.find(id);
        return it == skill_defs.end() ? nullptr : &it->second;
    }
    std::vector<NpcService> services(NpcServiceKind kind) const override {
        std::vector<NpcService> out;
        for (const auto& s : service_list)
            if (s.kind == kind) out.push_back(s);
        return out;
    }
    const ItemDef* item(int id) const override {
        const auto it = item_defs.find(id);
        return it == item_defs.end() ? nullptr : &it->second;
    }
    std::vector<ItemDef> items() const override {
        std::vector<ItemDef> out;
        out.reserve(item_defs.size());
        for (const auto& [id, def] : item_defs) out.push_back(def);
        return out;
    }
    EquipValueTable equip_values() const override { return value_table; }
    std::vector<LifeSkillDef> life_skills() const override { return life_skill_list; }
    std::vector<RecipeDef> recipes() const override { return recipe_list; }
    std::vector<RevivePoint> revive_points() const override { return revive_list; }
    // Đi đường an toàn: cùng MonsterSpawn đã dựng cho spawns(monster), gom theo map, theo mã quái tăng dần.
    std::vector<MonsterSpawn> map_spawns(int map) const override {
        std::vector<MonsterSpawn> out;
        for (const auto& [monster, list] : monsters)
            for (const auto& spawn : list)
                if (spawn.map == map) out.push_back(spawn);
        return out;
    }
    // Contract hái vật: điểm thu thập có mã code, theo map tăng dần rồi thứ tự trong file.
    std::vector<contracts::GrowPointDef> grow_points(int code) const override {
        std::vector<contracts::GrowPointDef> out;
        for (const auto& g : grow_list)
            if (g.code == code) out.push_back(g);
        return out;
    }
};

// Đọc file và băm SHA-256 theo đúng thứ tự đọc (tên tương đối, độ dài, nội dung).
class Source {
    fs::path root_;
    EVP_MD_CTX* digest_ = EVP_MD_CTX_new();

    void update(const void* data, std::size_t size) {
        if (EVP_DigestUpdate(digest_, data, size) != 1) fail("không băm được SHA-256");
    }

public:
    explicit Source(fs::path root) : root_(std::move(root)) {
        if (!digest_ || EVP_DigestInit_ex(digest_, EVP_sha256(), nullptr) != 1) {
            EVP_MD_CTX_free(digest_);
            fail("không khởi tạo được SHA-256");
        }
    }
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    ~Source() { EVP_MD_CTX_free(digest_); }

    [[nodiscard]] bool exists(const std::string& relative) const { return fs::is_regular_file(root_ / relative); }
    [[nodiscard]] bool directory(const std::string& relative) const { return fs::is_directory(root_ / relative); }
    [[nodiscard]] const fs::path& root() const { return root_; }

    std::string read(const std::string& relative) {
        const auto path = root_ / relative;
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec) fail("thiếu file " + relative);
        if (size > max_file) fail("file quá lớn: " + relative);
        std::string bytes(static_cast<std::size_t>(size), '\0');
        std::ifstream file(path, std::ios::binary);
        if (!file || !file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
            fail("không đọc được " + relative);
        const auto header = relative + '\0' + std::to_string(bytes.size()) + '\0';
        update(header.data(), header.size());
        update(bytes.data(), bytes.size());
        return bytes;
    }

    Element document(const std::string& relative) {
        Element root;
        std::string error;
        if (!xml::parse(read(relative), root, error)) fail(relative + ": " + error);
        return root;
    }

    std::string hex() {
        unsigned char out[EVP_MAX_MD_SIZE];
        unsigned size = 0;
        if (EVP_DigestFinal_ex(digest_, out, &size) != 1) fail("không băm được SHA-256");
        constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (unsigned i = 0; i < size; ++i) { result += digits[out[i] >> 4]; result += digits[out[i] & 15]; }
        return result;
    }
};

template <class Visit> void each(const Element& element, std::string_view tag, const Visit& visit) {
    if (element.name == tag) visit(element);
    for (const auto& child : element.children) each(child, tag, visit);
}

// Bỏ khoảng trắng hai đầu như XmlConvert.ToInt32 của XmlSerializer (config thật có ScriptID=" 200060").
std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) text.remove_suffix(1);
    return text;
}

std::optional<int> as_int(std::string_view text) {
    text = trimmed(text);
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

std::string text(const Element& element, std::string_view key) {
    const auto* value = element.attribute(key);
    return value ? *value : std::string{};
}

// Thuộc tính số nguyên bắt buộc.
int number(const Element& element, std::string_view key) {
    const auto value = as_int(text(element, key));
    if (!value) fail("thẻ " + element.name + " thiếu hoặc sai số " + std::string(key));
    return *value;
}

// Thuộc tính số nguyên không bắt buộc: thiếu thì dùng giá trị mặc định, có mà sai thì lỗi.
int number_or(const Element& element, std::string_view key, int fallback) {
    const auto* raw = element.attribute(key);
    if (!raw || raw->empty()) return fallback;
    const auto value = as_int(*raw);
    if (!value) fail("thẻ " + element.name + " sai số " + std::string(key));
    return *value;
}

std::optional<std::int64_t> as_int64(std::string_view text) {
    text = trimmed(text);
    std::int64_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

std::int64_t number64_or(const Element& element, std::string_view key) {
    const auto* raw = element.attribute(key);
    if (!raw || raw->empty()) return 0;
    const auto value = as_int64(*raw);
    if (!value) fail("thẻ " + element.name + " sai số " + std::string(key));
    return *value;
}

std::vector<std::string_view> split(std::string_view value, char sep) {
    std::vector<std::string_view> out;
    while (!value.empty()) {
        const auto at = value.find(sep);
        out.push_back(value.substr(0, at));
        if (at == std::string_view::npos) break;
        value.remove_prefix(at + 1);
    }
    return out;
}

bool flag(const Element* element, std::string_view key) {
    if (!element) return false;
    auto value = text(*element, key);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value == "true";
}

// Số ô mỗi chiều: luỹ thừa 2 nhỏ nhất đủ phủ kích thước map (GameMap.LoadObstruction).
int cells(int extent) {
    if (extent <= 0 || extent > max_extent) fail("kích thước map vượt giới hạn");
    return static_cast<int>(std::bit_ceil(static_cast<unsigned>((extent - 1) / cell_size + 1)));
}

struct MonsterDef { std::string name; int level = 0; bool ordinary = false; std::int64_t max_hp = 0; int seek = 0; };

std::map<int, MonsterDef> load_monsters(const Element& root) {
    std::map<int, MonsterDef> out;
    each(root, "Monster", [&](const Element& e) {
        const int id = number(e, "ID");
        const auto seek = as_int(text(e, "SeekRange"));   // như server mới (GameServer#61): thiếu, hỏng là lỗi, không có số mặc định
        if (!seek) fail("Config/KT_Monster/Monsters.xml: quái " + std::to_string(id) + " thiếu hoặc sai SeekRange");
        out[id] = {text(e, "Name"), number(e, "Level"), number(e, "MonsterType") == 0,
                   std::max<std::int64_t>(0, as_int64(text(e, "MaxHP")).value_or(0)),    // thiếu, hỏng: 0 là chưa biết
                   std::max(0, *seek)};
    });
    return out;
}

// Đòn đánh thường: đúng một kỹ năng vật lý một mục tiêu, không vũ khí, không hiệu ứng kèm theo.
std::optional<AttackSkill> load_attack(const Element& skills, const Element& properties) {
    static constexpr std::pair<const char*, const char*> exact[] = {
        {"Type", "5"}, {"FactionID", "0"}, {"SubID", "0"}, {"WeaponLimit", "11"}, {"TargetType", "enemy"},
        {"IsBasicWeaponSkill", "true"}, {"IsMelee", "true"}, {"IsPhysical", "true"}, {"IsDamageSkill", "true"},
        {"IsArua", "false"}, {"IsSkillNoTarget", "false"}, {"IsUseRage", "false"}, {"StartSkillID", "0"},
        {"BulletSkillID", "0"}, {"FinishSkillID", "0"}, {"VanishSkillID", "0"}, {"MaxSkillLevel", "1"},
        {"SkillCostType", "1"}, {"BulletCount", "1"}, {"IgnoreDistance", "false"}};

    std::map<std::string, const Element*> curves;
    each(properties, "Skill", [&](const Element& e) { curves[text(e, "Name")] = &e; });

    std::vector<AttackSkill> found;
    each(skills, "Skill", [&](const Element& skill) {
        for (const auto& [key, value] : exact) {
            const auto* actual = skill.attribute(key);
            if (!actual || *actual != value) return;
        }
        const auto curve = curves.find(text(skill, "Properties"));
        if (curve == curves.end() || curve->second->children.size() != 1) return;
        const auto& symbol = curve->second->children.front();
        if (symbol.name != "Symbol" || text(symbol, "Name") != "physicsenhance_p") return;
        bool values = false, zero = true;
        each(symbol, "SkillLevelValue", [&](const Element& v) { values = true; zero = zero && text(v, "Value") == "0"; });
        const int range = number(skill, "AttackRadius");
        if (values && zero && range > 20 && range <= 1000)
            found.push_back({number(skill, "ID"), range, number(skill, "RequireLevel")});
    });
    if (found.size() != 1) return std::nullopt;
    return found.front();
}

// Đáp án đúng của câu đố: dòng duy nhất có '#' sau dấu '|', đánh số từ 1.
std::vector<int> quiz_answers(std::string_view question) {
    const auto bar = question.find('|');
    if (bar == std::string_view::npos) return {};
    auto rest = question.substr(bar + 1);
    int correct = 0;
    for (int index = 1; !rest.empty(); ++index) {
        const auto end = rest.find('\n');
        if (rest.substr(0, end).find('#') != std::string_view::npos) {
            if (correct) return {};
            correct = index;
        }
        if (end == std::string_view::npos) break;
        rest.remove_prefix(end + 1);
    }
    return correct ? std::vector<int>{correct} : std::vector<int>{};
}

void load_quests(const Element& root, Data& data) {
    each(root, "Task", [&](const Element& e) {
        QuestDef q;
        q.id = number(e, "ID");
        q.kind = number(e, "TaskClass");
        q.min_level = number(e, "MinLevel");
        q.accept_npc = number(e, "SourceNPC");
        q.accept_map = number(e, "SourceMapCode");
        q.finish_npc = number(e, "DestNPC");
        q.finish_map = number(e, "DestMapCode");
        q.next = std::max(number(e, "NextTask"), 0);
        const int type = number(e, "TargetType");
        if (type >= 0 && type <= static_cast<int>(QuestTarget::join_event)) q.target = static_cast<QuestTarget>(type);
        q.target_map = number(e, "TargetMapCode");
        q.target_id = number(e, "TargetNPC");
        q.target_count = number(e, "TargetNum");
        if (q.target == QuestTarget::monster_drop) {
            q.target_item = as_int(text(e, "PropsName")).value_or(0);
            q.drop_percent = number(e, "FallPercent");
        }
        if (q.target == QuestTarget::answer) q.answers = quiz_answers(text(e, "QuestionTable"));
        // Điều kiện nhận: config ghi 0 hoặc -1 khi không ràng buộc; QuestDef dùng 0.
        q.max_level = std::max(number_or(e, "MaxLevel", 0), 0);
        q.sex = std::max(number_or(e, "SexCondition", 0), 0);
        q.faction = std::max(number_or(e, "OccupCondition", 0), 0);
        q.prev = std::max(number_or(e, "PrevTask", 0), 0);
        // PropsName: một hoặc nhiều mã vật phẩm cách nhau bởi ','; server dùng chung TargetNum cho cả danh sách.
        // split trả string_view: giữ chuỗi gốc trong biến để view không trỏ vào chuỗi tạm đã hủy.
        const auto props = text(e, "PropsName");
        for (const auto part : split(props, ',')) {
            const auto item = as_int(part);
            if (item && *item > 0) q.target_items.push_back({*item, q.target_count});
        }
        // TargetPos "x|y"; "-1|-1" hoặc "0|0" nghĩa là không chỉ định vị trí.
        const auto target_pos = text(e, "TargetPos");
        if (const auto pos = split(target_pos, '|'); pos.size() == 2) {
            const auto x = as_int(pos[0]), y = as_int(pos[1]);
            if (x && y && *x > 0 && *y > 0) q.target_pos = contracts::Point{*x, *y};
        }
        q.question = text(e, "QuestionTable");
        q.reward.exp = number64_or(e, "Experienceaward");
        q.reward.silver = number64_or(e, "Bac");
        q.reward.bound_silver = number64_or(e, "BacKhoa");
        q.reward.bound_coins = number64_or(e, "DongKhoa");
        // Taskaward "id,số[,khóa]#id,số[,khóa]". Dạng lạ thì coi như thưởng không biết trước, không đoán.
        q.reward.other = !text(e, "OtherTaskaward").empty() || !text(e, "RandomTaskaward").empty();
        const auto award = text(e, "Taskaward");
        for (const auto entry : split(award, '#')) {
            const auto fields = split(entry, ',');
            const auto item = fields.size() >= 2 ? as_int(fields[0]) : std::nullopt;
            const auto count = fields.size() >= 2 ? as_int64(fields[1]) : std::nullopt;
            if (fields.size() > 3 || !item || !count || *item <= 0 || *count <= 0) { q.reward.other = true; continue; }
            q.reward.items.push_back({*item, *count});
        }
        if (q.id <= 0) fail("ID nhiệm vụ không hợp lệ");
        if (!data.quests.emplace(q.id, std::move(q)).second) fail("trùng ID nhiệm vụ");
    });
    // SystemTasks.xml vẫn bắt buộc, nhưng <Tasks /> rỗng nạp được (config thu nhỏ của test B4 chỉ cần map, vật phẩm).
}

// Chính tuyến: chuỗi TaskClass=0 nối theo NextTask. Nhiều điểm đầu thì lấy chuỗi dài nhất
// (bằng nhau thì ID nhỏ hơn); vòng lặp bị cắt ở lần gặp lại đầu tiên.
std::vector<int> main_chain(const std::map<int, QuestDef>& quests) {
    std::set<int> pointed, roots;
    for (const auto& [id, q] : quests)
        if (q.kind == 0 && q.next > 0) pointed.insert(q.next);
    for (const auto& [id, q] : quests)
        if (q.kind == 0 && !pointed.contains(id)) roots.insert(id);
    return [&] {
        std::vector<int> best;
        for (int start : roots) {
            std::vector<int> path;
            std::set<int> seen;
            for (auto it = quests.find(start); it != quests.end() && it->second.kind == 0 && seen.insert(it->first).second;
                 it = quests.find(it->second.next))
                path.push_back(it->first);
            if (path.size() > best.size()) best = std::move(path);
        }
        return best;
    }();
}

// Map thiếu một trong các file này thì bỏ qua cả map.
constexpr const char* map_files[] = {"Obs.xml", "Obs.txt", "MapSetting.xml", "npcs.xml", "teleports.xml", "Monsters.xml"};

// NPC có script trên một map đã nạp (npcs.xml@ScriptID > 0).
struct NpcScript {
    int map = 0, npc = 0, script = 0;
    auto operator<=>(const NpcScript&) const = default;
};

// Tâm vùng nằm ở ô bị chặn thì quái không đứng ở đó: server chọn đều một ô trong hình vuông nửa cạnh radius, ô bị chặn thì lấy ô đi
// được đầu tiên theo 8 hướng, xa dần (Global.GetMapPointByGridXY và GetAGridPointIn4Direction, Logic/Global/Global.cs:827-1005). Trả các
// chỗ quái hiện ra thật, gom theo cụm, cụm hay gặp nhất trước; rỗng khi không ô nào đi được.
std::vector<contracts::SpawnArea> landings(const MapInfo& map, const contracts::SpawnArea& area) {
    constexpr int cluster = 400 / cell_size;   // nửa tầm nhìn 800: đứng ở tâm cụm là thấy cả cụm
    const auto open = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < map.cols - 1 && y < map.rows - 1 && x * cell_size < map.width && y * cell_size < map.height &&
               map.walkable[std::size_t(x) * std::size_t(map.rows) + std::size_t(y)] == 1;
    };
    const int cx = area.at.x / cell_size, cy = area.at.y / cell_size, half = area.radius / cell_size;
    if (open(cx, cy)) return {area};
    static constexpr std::pair<int, int> around[] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}, {1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    std::map<std::pair<int, int>, int> seen;   // ô quái hiện ra -> số ô của hình vuông dẫn tới nó
    for (int x = std::max(0, cx - half); x <= std::min(map.cols - 1, cx + half); ++x)
        for (int y = std::max(0, cy - half); y <= std::min(map.rows - 1, cy + half); ++y) {
            if (open(x, y)) { ++seen[{x, y}]; continue; }
            bool found = false;
            for (int far = 1; !found && far < std::max(map.cols, map.rows); ++far)
                for (const auto& [dx, dy] : around)
                    if (open(x + dx * far, y + dy * far)) { ++seen[{x + dx * far, y + dy * far}]; found = true; break; }
        }
    std::vector<std::pair<int, contracts::SpawnArea>> groups;
    while (!seen.empty()) {
        const auto top = std::max_element(seen.begin(), seen.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
        int weight = 0, reach = 0;
        std::erase_if(seen, [&](const auto& cell) {
            const int away = std::max(std::abs(cell.first.first - top.first), std::abs(cell.first.second - top.second));
            if (away > cluster) return false;
            weight += cell.second; reach = std::max(reach, away);
            return true;
        });
        groups.push_back({weight, {{top.first * cell_size + cell_size / 2, top.second * cell_size + cell_size / 2}, reach * cell_size, area.count}});
    }
    std::stable_sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<contracts::SpawnArea> out;
    for (const auto& g : groups) out.push_back(g.second);
    return out;
}

void load_map(Source& source, int id, int level, const std::string& code, const std::string& type,
              const std::map<int, MonsterDef>& catalog, Data& data, std::vector<NpcScript>& scripts) {
    const auto dir = "MapConfig/" + code + "/";
    for (const char* file : map_files)
        if (!source.exists(dir + file)) return;

    MapInfo info;
    info.id = id;
    info.level = level;
    info.cell = cell_size;
    const auto obs = source.document(dir + "Obs.xml");
    info.width = number(obs, "MapWidth");
    info.height = number(obs, "MapHeight");
    info.cols = cells(info.width);
    info.rows = cells(info.height);
    const auto mask = source.read(dir + "Obs.txt");
    if (mask.size() != static_cast<std::size_t>(info.cols) * static_cast<std::size_t>(info.rows))
        fail(dir + "Obs.txt sai kích thước");
    info.walkable.reserve(mask.size());
    for (char byte : mask) info.walkable.push_back(byte == 1 ? 1 : 0);

    const auto setting = source.document(dir + "MapSetting.xml");
    const auto* base = setting.child("Base");
    info.copy_scene = flag(base, "IsCopyScene");
    const auto* skill = setting.child("Skill");
    info.allow_attack = flag(skill, "AllowUseSkill") && flag(skill, "AllowUseOffensiveSkill") && text(*skill, "BanSkills").empty();
    // B4 (GameMap.cs:340-396). Thiếu thẻ <Item> thì cho dùng vật phẩm (contract); BanItems ngăn bởi ';'.
    info.type = type;
    info.allow_pk = flag(base, "AllowPK");
    info.sit_heal_hp = base ? number_or(*base, "SitHealHP", 0) : 0;
    if (const auto* item = setting.child("Item")) {
        info.allow_use_item = flag(item, "AllowUseItem");
        const auto banned = text(*item, "BanItems");
        for (const auto part : split(banned, ';')) {
            const auto id = as_int(part);
            if (!id) fail(dir + "MapSetting.xml sai BanItems");
            info.banned_items.push_back(*id);
        }
    }
    info.allow_revive_at_pos = flag(setting.child("Revive"), "AllowReviveAtPos");
    // B6 (GameMap.cs:375-381): quyền tổ đội của map. Thiếu thẻ <Team> hoặc thuộc tính thì cờ đó false.
    const auto* team = setting.child("Team");
    info.team = {flag(team, "AllowTeam"), flag(team, "AllowCreateTeam"), flag(team, "AllowInviteToTeam"),
                 flag(team, "AllowJoinTeam"), flag(team, "AllowLeaveTeam"), flag(team, "AllowKickFromTeam"),
                 flag(team, "AllowChangeTeamLeader")};

    each(source.document(dir + "npcs.xml"), "NPC", [&](const Element& e) {
        const int npc = number(e, "Code");
        data.npc_spots.emplace(npc, NpcSpot{id, npc, {number(e, "X"), number(e, "Y")}});
        // ScriptID chỉ dùng cho dịch vụ (B3): sai hoặc thiếu thì coi như NPC không có script.
        if (const auto script = as_int(text(e, "ScriptID")); script && *script > 0) scripts.push_back({id, npc, *script});
    });
    each(source.document(dir + "teleports.xml"), "Teleport", [&](const Element& e) {
        data.all_gates.push_back({id, number(e, "Code"), {number(e, "X"), number(e, "Y")}, number(e, "Radius"),
                                  number(e, "To"), {number(e, "ToX"), number(e, "ToY")}});
        // Cổng chỉ cho một phe đi (Tống Kim): server bỏ qua đích, tự chọn chỗ ra (KT_TCPHandler_Map.cs:336-349).
        if (const auto camp = as_int(text(e, "Camp")); camp && *camp > 0)
            data.camp_gates[id].try_emplace(*camp, contracts::SongJinGate{number(e, "Code"), {number(e, "X"), number(e, "Y")}, number(e, "Radius")});
    });

    std::map<int, MonsterSpawn> found;
    each(source.document(dir + "Monsters.xml"), "Monster", [&](const Element& e) {
        const int monster = number(e, "Code");
        const int count = number(e, "Num");
        if (count <= 0) return;
        auto& spawn = found[monster];
        spawn.map = id;
        spawn.monster = monster;
        // Quái không có trong danh mục vẫn được giữ, nhưng không coi là quái thường.
        if (const auto def = catalog.find(monster); def != catalog.end()) {
            spawn.level = def->second.level;
            spawn.name = def->second.name;
            spawn.ordinary = def->second.ordinary;
            spawn.max_hp = def->second.max_hp;
        }
        // Timeslot: giây, server đổi ra RespawnTime. Quái sinh ở nhiều dòng thì lấy lúc mọc lại sớm nhất.
        if (const auto slot = as_int(text(e, "Timeslot")); slot && *slot > 0) {
            const auto ms = std::uint64_t(*slot) * 1000;
            spawn.respawn_ms = spawn.respawn_ms ? std::min(spawn.respawn_ms, ms) : ms;
        }
        const contracts::SpawnArea area{{number(e, "X"), number(e, "Y")}, number(e, "Radius"), count};
        // Quái không thường chỉ có một chỗ, nên chỗ đó phải là nơi nó hiện ra thật. Quái thường có nhiều bãi: giữ nguyên số bãi và thứ tự.
        const auto real = spawn.ordinary ? std::vector<contracts::SpawnArea>{} : landings(info, area);
        if (real.empty()) spawn.areas.push_back(area);
        else spawn.areas.insert(spawn.areas.end(), real.begin(), real.end());
    });
    for (auto& [monster, spawn] : found) data.monsters[monster].push_back(std::move(spawn));

    // Contract hái vật: điểm thu thập (KTGrowPointManager.cs:30-55). Thiếu file thì map không có điểm, như server; có
    // file mà thiếu hoặc sai thuộc tính thì lỗi nạp, như GrowPointXML.Parse (GrowPointXML.cs:49-60) ném lỗi.
    if (source.exists(dir + "GrowPoints.xml")) {
        each(source.document(dir + "GrowPoints.xml"), "GrowPoint", [&](const Element& e) {
            contracts::GrowPointDef g;
            g.map = id;
            g.code = number(e, "Code");
            const auto* name = e.attribute("Name");
            if (!name) fail(dir + "GrowPoints.xml: thẻ GrowPoint thiếu Name");
            g.name = *name;
            g.at = {number(e, "PosX"), number(e, "PosY")};
            const auto collect = as_int64(text(e, "CollectTick"));
            const auto respawn = as_int64(text(e, "RespawnTime"));
            if (!collect || !respawn) fail(dir + "GrowPoints.xml: thẻ GrowPoint thiếu hoặc sai CollectTick/RespawnTime");
            g.collect_ms = *collect;
            g.respawn_ms = *respawn;
            const int script = number(e, "ScriptID");
            g.script = script < 0 ? 0 : script;
            auto interrupt = text(e, "InteruptIfTakeDamage");
            std::transform(interrupt.begin(), interrupt.end(), interrupt.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            interrupt = std::string(trimmed(interrupt));
            if (interrupt != "true" && interrupt != "false") fail(dir + "GrowPoints.xml: thẻ GrowPoint sai InteruptIfTakeDamage");
            g.interrupt_on_damage = interrupt == "true";
            data.grow_list.push_back(std::move(g));
        });
    }

    data.maps.emplace(id, std::move(info));
}

bool truthy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value == "1" || value == "true";
}

// Số nguyên không bắt buộc, đọc dễ dãi: thiếu hoặc sai thì fallback (dữ liệu B3 không làm hỏng lần nạp cũ).
int loose(const Element& element, std::string_view key, int fallback = 0) {
    return as_int(text(element, key)).value_or(fallback);
}

// Phái và nhánh: Faction.xml, trọng số tiềm năng theo FactionID + SubID trong FactionAttributes.xml.
void load_factions(Source& source, Data& data) {
    const std::string factions = "Config/KT_Faction/Faction.xml";
    const std::string attributes = "Config/KT_Faction/FactionAttributes.xml";
    if (!source.exists(factions)) return;
    const auto root = source.document(factions);
    std::map<std::pair<int, int>, std::array<int, 4>> weights;
    if (source.exists(attributes))
        each(source.document(attributes), "Attribute", [&](const Element& e) {
            weights.emplace(std::pair{loose(e, "FactionID", -1), loose(e, "SubID", -1)},
                            std::array<int, 4>{loose(e, "StrPerLevel"), loose(e, "DexPerLevel"), loose(e, "StaPerLevel"), loose(e, "IntPerLevel")});
        });
    each(root, "Faction", [&](const Element& e) {
        FactionDef faction;
        faction.id = number(e, "ID");
        faction.name = text(e, "Name");
        faction.element = loose(e, "Elemental");
        faction.sex_limit = loose(e, "Gender", -1);
        for (const auto& sub : e.children) {
            if (sub.name != "Sub") continue;
            FactionRoute route;
            route.id = number(sub, "ID");
            route.name = text(sub, "Name");
            route.physical = truthy(text(sub, "IsPhysical"));
            for (const auto& skill : sub.children)
                if (skill.name == "Skill") route.skills.push_back(number(skill, "ID"));
            if (const auto w = weights.find({faction.id, route.id}); w != weights.end()) route.potential_weights = w->second;
            faction.routes.push_back(std::move(route));
        }
        data.faction_list.push_back(std::move(faction));
    });
}

// Chi phí theo cấp 1..50 của <Value ID="1"> trong <Symbol Name="skill_cost_v">, đúng SkillConfigAttribute.Parse +
// MakeChildLevel (SkillConfigAttribute.cs:62-159) và SkillDataEx.cs:407-455: Value đọc số nguyên, nội suy bằng float, cấp
// dưới mốc đầu là 0, sau mốc cuối kéo theo độ dốc đoạn cuối, mỗi cấp lấy (int). Không có symbol thì rỗng.
std::vector<int> skill_cost(const Element* curve) {
    constexpr int max_level = 50;   // SkillDataEx.SystemMaxLevel
    if (!curve) return {};
    const Element* symbol = nullptr;
    for (const auto& s : curve->children)
        if (s.name == "Symbol" && text(s, "Name") == "skill_cost_v") symbol = &s;   // trùng tên: bản sau ghi đè
    if (!symbol) return {};
    std::vector<int> cost(max_level, 0);
    const Element* value = nullptr;
    for (const auto& v : symbol->children)
        if (v.name == "Value" && as_int(text(v, "ID")) == 1) value = &v;
    if (!value) return cost;   // server có symbol nhưng không có Value 1: nValue[0] = 0 ở mọi cấp
    std::map<int, float> marks;   // Level -> Value; trùng Level thì bản sau ghi đè như Dictionary của server
    for (const auto& m : value->children) {
        if (m.name != "SkillLevelValue") continue;
        const auto level = as_int(text(m, "Level"));
        const auto amount = as_int(text(m, "Value"));
        if (level && amount) marks[*level] = static_cast<float>(*amount);
    }
    if (marks.empty()) return cost;
    std::map<int, float> levels = marks;
    float last_delta = 0;
    for (auto it = std::next(marks.begin()); it != marks.end(); ++it) {
        const auto& [l0, v0] = *std::prev(it);
        const auto& [l1, v1] = *it;
        const float delta = (v1 - v0) / static_cast<float>(l1 - l0);
        for (int j = l0 + 1; j < l1; ++j) levels[j] = v0 + delta * static_cast<float>(j - l0);
        last_delta = delta;
    }
    const auto& [last_level, last_value] = *marks.rbegin();
    for (int j = last_level + 1; j <= max_level; ++j) levels[j] = last_value + last_delta * static_cast<float>(j - last_level);
    for (int j = 1; j <= max_level; ++j)
        if (const auto it = levels.find(j); it != levels.end()) cost[j - 1] = static_cast<int>(it->second);
    return cost;
}

void load_skills(const Element& skills, const Element& properties, Data& data) {
    std::map<std::string, const Element*> curves;
    each(properties, "Skill", [&](const Element& e) { curves[text(e, "Name")] = &e; });
    each(skills, "Skill", [&](const Element& e) {
        const auto id = as_int(text(e, "ID"));
        if (!id) return;
        SkillDef def{*id, loose(e, "FactionID"), loose(e, "SubID"), loose(e, "RequireLevel"),
                     loose(e, "MaxSkillLevel"), truthy(text(e, "IsPhysical")), truthy(text(e, "IsDamageSkill"))};
        // B4: thuộc tính server kiểm khi đánh (KTSkillManager.cs:283-360).
        def.type = loose(e, "Type");
        def.target_enemy = text(e, "TargetType") == "enemy";
        def.target_self = text(e, "TargetType") == "self";
        def.range = loose(e, "AttackRadius");
        def.melee = truthy(text(e, "IsMelee"));
        def.aura = truthy(text(e, "IsArua"));
        def.weapon_limit = loose(e, "WeaponLimit");
        def.horse_limit = truthy(text(e, "HorseLimit"));
        // Contract nội lực: loại và chi phí theo cấp (KTSkillManager.cs:383-402).
        def.cost_type = loose(e, "SkillCostType", -1);
        const auto curve = curves.find(text(e, "Properties"));
        def.cost = skill_cost(curve == curves.end() ? nullptr : curve->second);
        data.skill_defs.emplace(*id, std::move(def));
    });
}

const std::string lua_root = "../LuaScripts/";

// Dir trong ScriptIndex.xml thành đường dẫn tương đối với config_root; không cho thoát khỏi LuaScripts.
std::optional<std::string> script_file(std::string dir) {
    std::replace(dir.begin(), dir.end(), '\\', '/');
    const fs::path path(dir);
    if (dir.empty() || path.is_absolute()) return std::nullopt;
    for (const auto& part : path)
        if (part == ".." || part == ".") return std::nullopt;
    return lua_root + path.generic_string();
}

// Vật phẩm có script: ItemDef::script > 0 của đúng danh mục server nạp (sửa ở contract B4, không còn đọc TotalItem).
std::vector<std::pair<int, int>> item_scripts(const Data& data) {
    std::vector<std::pair<int, int>> out;
    for (const auto& [id, def] : data.item_defs)
        if (id > 0 && def.script > 0) out.emplace_back(id, def.script);
    return out;
}

// Phần của danh mục vật phẩm chỉ dùng lúc nạp: thứ tự server nạp (ItemManager.TotalItem) và ListExtPram của từng món.
struct ItemCatalog { std::vector<int> order; std::map<int, std::map<int, int>> ext; };

// Rương ngẫu nhiên (KiemTheMobile#438, ItemRandomBox.cs). Thiếu file hoặc file sai thì rỗng, bot để rương trong túi.
std::map<int, contracts::ItemRandomBox> load_random_boxes(Source& source, const Data& data) {
    const std::string file = "Config/KT_Item/KT_ConfigRandomBox.xml";
    if (!source.exists(file)) return {};
    try {
        std::map<int, contracts::ItemRandomBox> out;
        const auto root = source.document(file);
        for (const auto& box : root.children) {
            if (box.name != "Boxs") continue;
            // GetTotalSpaceNeedToTakeItem cho một rương: Stack nhỏ nhất chia chính nó, cộng số món Type 0, trừ 1. Không có món nào thì server không
            // đòi ô, ở đây tính 1 vì 0 nghĩa là không mở được.
            int items = 0;
            bool known = true;
            for (const auto& e : box.children)
                if (e.name == "Items" && number(e, "Type") == 0) { ++items; known = known && data.item_defs.contains(number(e, "ItemID")); }
            if (known) out[number(box, "IDBox")] = {std::max(items, 1), std::max(number_or(box, "LimitDay", 0), 0), std::max(number_or(box, "LimitWeek", 0), 0)};
        }
        return out;
    } catch (const std::exception&) { return {}; }
}

// ItemDef::energy, ItemDef::opens từ script của vật phẩm (KiemTheMobile#331, item_use.hpp); random_box, repute (KiemTheMobile#438).
void load_item_use(int id, std::string_view script, const ItemCatalog& catalog, const std::map<int, contracts::ItemRandomBox>& boxes, Data& data) {
    auto& item = data.item_defs.at(id);
    static const std::map<int, int> none;
    const auto found = catalog.ext.find(id);
    const auto& ext = found == catalog.ext.end() ? none : found->second;
    if (const auto e = lua::energy(script)) {
        item.energy = {e->gather.of(item.level, ext), e->make.of(item.level, ext), e->per_day};
        if (item.energy.gather + item.energy.make <= 0) item.energy = {};
    }
    if (const auto r = lua::repute(script)) {
        item.repute = {r->points.of(item.level, ext), r->per_day};
        if (item.repute.points <= 0) item.repute = {};
    }
    if (const auto box = boxes.find(int(item.value)); item.stack <= 1 && box != boxes.end() && lua::opens_random(script)) item.random_box = box->second;
    const auto o = lua::opens(script);
    if (!o) return;
    const auto at = [&](int index) { const auto it = ext.find(index); return it == ext.end() ? -1 : it->second; };   // GetExtParam: thiếu là -1
    const int genre = at(o->genre), detail = at(o->detail), particular = at(o->particular), level = at(o->level), count = at(o->count);
    if (genre == -1 || count <= 0) return;
    // Player.FindItemID: món đầu tiên khớp cả bốn số, theo thứ tự server nạp.
    for (const int other : catalog.order) {
        const auto& d = data.item_defs.at(other);
        if (d.genre != genre || d.detail != detail || d.particular != particular || d.level != level) continue;
        if (other != id) item.opens = {other, count};
        return;
    }
}

// Tiêu Dao Cốc (KiemTheMobile#387, XoYo.cs:Parse). Thiếu file hoặc file sai thì rỗng, như EliteEnergyDrop: bot vẫn làm việc khác được.
// NPC ghi danh, lựa chọn, giờ mở do load_services điền từ script.
void load_xoyo(Source& source, Data& data) {
    const std::string file = "Config/KT_CopyScenes/XoYo.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::XoyoDef out;
        out.min_level = number(root, "RequireLevel");
        out.rounds_per_day = number(root, "LimitRoundEachDay");
        out.stages = number(root, "MaxStage");
        const auto at = [](const Element& e, const char* x, const char* y) { return contracts::Point{number(e, x), number(e, y)}; };
        for (const auto& e : root.children) {
            if (e.name == "RegisterMap") out.register_map = number(e, "ID");
            else if (e.name == "WaitingMap") out.waiting_map = number(e, "ID");
            else if (e.name == "Repute") {
                for (const auto& s : e.children) {
                    if (s.name != "Stage") continue;
                    std::vector<int> each_pass;
                    for (const char* round : {"OneRound", "TwoRound", "ThreeRound", "FourRound", "FiveRound"}) each_pass.push_back(number(s, round));
                    out.rewards[number(s, "Difficulty")] = std::move(each_pass);
                }
            } else if (e.name == "Map") {
                contracts::XoyoStage stage;
                stage.map = number(e, "ID");
                stage.difficulty = number(e, "Difficulty");
                stage.kill_only = text(e, "Type") == "KillMonster";
                const int duration = number(e, "Duration");
                if (duration <= 0) fail("Duration = " + std::to_string(duration) + " không hợp lệ");
                stage.duration_ms = std::uint64_t(duration);
                stage.enter = at(e, "EnterPosX", "EnterPosY");
                for (const auto& f : e.children)   // Guardian: hộ vệ của ải cơ quan, cũng phải hạ hết
                    if (f.name == "Monster" || f.name == "Guardian" || f.name == "Boss")
                        stage.foes.push_back({number(f, "ID"), at(f, "PosX", "PosY"), number(f, "BaseHP"), number(f, "HPIncreaseEachLevel"), f.name == "Boss"});
                out.maps.push_back(std::move(stage));
            }
        }
        if (out.register_map <= 0 || out.waiting_map <= 0) fail("thiếu RegisterMap hoặc WaitingMap");
        data.xoyo_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Tiêu Dao Cốc\n";
    }
}

// Du Long Các (KiemTheMobile#389, YouLong.cs:Parse). Thiếu file hoặc file sai thì rỗng, như Tiêu Dao Cốc. NPC vào do load_services điền từ script.
void load_you_long(Source& source, Data& data) {
    const std::string file = "Config/KT_CopyScenes/YouLong.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::YouLongDef out;
        out.min_level = number(root, "RequireLevel");
        out.fights_per_day = number(root, "LimitRoundPerDay");
        out.ticket_item = number(root, "RequireItem");
        const int kick = number(root, "KickOutIfNoChallengeFor");
        const auto at = [](const Element& e) { return contracts::Point{number(e, "PosX"), number(e, "PosY")}; };
        for (const auto& e : root.children) {
            if (e.name == "Map") out.map = number(e, "ID");
            else if (e.name == "NPC") { out.host_npc = number(e, "ID"); out.host_at = at(e); }
            else if (e.name == "Boss") {
                out.boss = number(e, "ID"); out.boss_at = at(e);
                out.boss_hp = number(e, "BaseHP"); out.boss_hp_per_level = number(e, "HPIncreaseEachLevel");
            } else if (e.name == "Awards") out.again_max = number(e, "MaxTryTime");
        }
        if (out.map <= 0 || out.host_npc <= 0 || out.boss <= 0 || out.ticket_item <= 0 || out.boss_hp <= 0 || kick <= 0) fail("thiếu Map, NPC, Boss, RequireItem hoặc KickOutIfNoChallengeFor");
        out.idle_kick_ms = std::uint64_t(kick);
        data.you_long_def = out;
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Du Long Các\n";
    }
}

// Bí Cảnh (KiemTheMobile#392, MiJing.cs:Parse). Thiếu file hoặc file sai thì rỗng, như Tiêu Dao Cốc. NPC và lựa chọn do load_services điền.
void load_mi_jing(Source& source, Data& data) {
    const std::string file = "Config/KT_CopyScenes/MiJing.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::MiJingDef out;
        out.min_level = number(root, "RequireLevel");
        out.rounds_per_day = number(root, "LimitRoundPerDay");
        out.duration_ms = std::uint64_t(std::max(0, number(root, "Duration")));
        for (const auto& e : root.children) {
            if (e.name == "MapInfo") out.map = number(e, "ID");
            else if (e.name == "MapItem") out.ticket = number(e, "ID");
            else if (e.name == "Monsters")
                for (const auto& f : e.children)
                    if (f.name == "Monster")
                        out.foes.push_back({number(f, "ID"), {number(f, "PosX"), number(f, "PosY")}, number(f, "BaseHP"), number(f, "HPIncreaseEachLevel"), number(f, "AIType") != 0});
        }
        if (out.map <= 0 || out.ticket <= 0 || !out.duration_ms || out.foes.empty()) fail("thiếu MapInfo, MapItem, Duration hoặc Monsters");
        data.mi_jing_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Bí Cảnh\n";
    }
}

// Thiên Võ Đường (KiemTheMobile#517, DojoConfig.cs:Parse). Thiếu file hoặc Enable="false" là server không mở chuỗi: rỗng, không cảnh báo.
void load_dojo(Source& source, Data& data) {
    const std::string file = "Config/KT_Activity/Dojo.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        if (!flag(&root, "Enable")) return;
        // "a<sep>b;a<sep>b": Targets là "mã:số lượng", Points là "x,y".
        const auto pairs = [](const Element& e, std::string_view key, char sep) {
            std::vector<std::pair<int, int>> out;
            const auto raw = text(e, key);
            for (const auto one : split(raw, ';')) {
                if (one.empty()) continue;
                const auto parts = split(one, sep);
                const auto a = parts.size() == 2 ? as_int(parts[0]) : std::nullopt, b = parts.size() == 2 ? as_int(parts[1]) : std::nullopt;
                if (!a || !b) fail("thẻ " + e.name + " sai " + std::string(key) + "=\"" + raw + "\"");
                out.emplace_back(*a, *b);
            }
            return out;
        };
        const auto foes = [&](const Element& e, std::string_view targets, std::string_view points) {
            const auto at = pairs(e, points, ',');
            std::vector<contracts::DojoFoe> out;
            std::size_t total = 0;
            for (const auto& [monster, count] : pairs(e, targets, ':')) {
                if (count <= 0) fail(std::string(targets) + " có số con không hợp lệ");
                total += std::size_t(count);
                for (int i = 0; i < count && out.size() < at.size(); ++i) out.push_back({monster, {at[out.size()].first, at[out.size()].second}});
            }
            if (total != at.size()) fail(text(e, targets) + " cần " + std::to_string(total) + " chỗ đứng, " + std::string(points) + " ghi " + std::to_string(at.size()));
            return out;
        };
        static constexpr std::pair<std::string_view, contracts::DojoStepKind> kinds[] = {
            {"choose", contracts::DojoStepKind::choose}, {"go", contracts::DojoStepKind::go}, {"kill", contracts::DojoStepKind::kill},
            {"rescue", contracts::DojoStepKind::rescue}, {"reach", contracts::DojoStepKind::reach}, {"join", contracts::DojoStepKind::join}};
        contracts::DojoDef out;
        out.skill_level = number(root, "SkillLevel");
        out.max_mana_percent = number(root, "MaxManaPercent");
        for (const auto& e : root.children) {
            if (e.name == "Boss") { out.boss = number(e, "ID"); out.calls = foes(e, "CallTargets", "CallPoints"); }
            each(e, "Stage", [&](const Element& s) {
                contracts::DojoStage stage{number(s, "ID"), {}};
                each(s, "Step", [&](const Element& t) {
                    const auto type = text(t, "Type");
                    const auto kind = std::find_if(std::begin(kinds), std::end(kinds), [&](const auto& k) { return k.first == type; });
                    if (kind == std::end(kinds)) fail("Type=\"" + type + "\" lạ");
                    stage.steps.push_back({kind->second, number(t, "Map"), {number(t, "X"), number(t, "Y")}, number_or(t, "Radius", 0), foes(t, "Targets", "Points")});
                });
                if (stage.steps.empty()) fail("chặng " + std::to_string(stage.id) + " không có bước nào");
                out.stages.push_back(std::move(stage));
            });
            each(e, "Kit", [&](const Element& k) {
                contracts::DojoKit kit{number(k, "Faction"), number(k, "Route"), {}};
                const auto skills = text(k, "Skills");
                for (const auto raw : split(skills, ',')) {
                    const auto id = as_int(raw);
                    if (!id) fail("Kit sai Skills=\"" + skills + "\"");
                    kit.skills.push_back(*id);
                }
                out.kits.push_back(std::move(kit));
            });
        }
        if (out.stages.empty() || out.kits.empty()) fail("thiếu Stages hoặc Kits");
        data.dojo_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Thiên Võ Đường\n";
    }
}

// Vượt ải gia tộc (KiemTheMobile#395, FamilyFuBen.cs). NPC và lựa chọn do load_services điền. Bước có cơ quan hoặc hộ vệ thì bot chưa biết làm: coi như không có.
void load_family_fuben(Source& source, Data& data) {
    const std::string file = "Config/KT_CopyScenes/FamilyFuBen.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::FamilyFubenDef out;
        const auto at = [](const Element& e) { return contracts::Point{number(e, "PosX"), number(e, "PosY")}; };
        for (const auto& e : root.children) {
            if (e.name == "Config") {
                out.min_level = number(e, "MinLevel");
                out.rounds_per_week = number(e, "MaxParticipatedTimesPerWeek");
                out.prepare_ms = std::uint64_t(std::max(0, number(e, "PrepareDuration")));
                out.duration_ms = std::uint64_t(std::max(0, number(e, "Duration")));
            } else if (e.name == "Map") {
                out.map = number(e, "MapID");
                out.enter = {number(e, "EnterPosX"), number(e, "EnterPosY")};
            } else if (e.name == "Item") {
                out.coin = number_or(e, "FamilyCoinItemID", 0);
                out.coin_per_boss = std::max(0, number_or(e, "FamilyCoinPerBoss", 0));   // dữ liệu trước KiemTheMobile#460 không có
            }
        }
        each(root, "Step", [&](const Element& step) {
            for (const auto& e : step.children) {
                if (e.name == "Guardian" || e.name == "Trigger") fail("bước " + text(step, "ID") + " có cơ quan hoặc hộ vệ");
                if (e.name == "Boss") out.bosses.push_back({number(e, "ID"), at(e), number(e, "BaseHP"), number(e, "HPIncreaseEachLevel"), true});
                if (e.name == "Teleport" && number(e, "ToPosX") == -1 && number(e, "ToPosY") == -1) out.exit = at(e);   // về chỗ báo danh (DoTeleportLogic)
            }
        });
        if (out.min_level <= 0 || out.rounds_per_week <= 0 || !out.duration_ms || !data.map(out.map) || out.bosses.empty()) fail("thiếu cấp, lượt, thời gian, map hoặc trùm");
        data.family_fuben_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Vượt ải gia tộc\n";
    }
}

// Quân doanh (KiemTheMobile#396, MilitaryCamp.cs). NPC và lựa chọn do load_services điền. Có một phần không dùng được (dữ liệu cũ chỉ là mẫu) thì coi như không có.
void load_military_camp(Source& source, Data& data) {
    const std::string file = "Config/KT_CopyScenes/MilitaryCamp.xml";
    if (!source.exists(file)) return;
    try {
        using contracts::CampTaskKind;
        const auto root = source.document(file);
        contracts::MilitaryCampDef out;
        std::vector<Data::CampNpc> npcs;
        const auto at = [](const Element& e) { return contracts::Point{number(e, "PosX"), number(e, "PosY")}; };
        const auto foe = [&](const Element& e, bool boss) { return contracts::XoyoFoe{number(e, "ID"), at(e), number(e, "BaseHP"), number(e, "HPIncreaseEachLevel"), boss}; };
        const auto trigger = [](const Element& e) {
            return contracts::CampTrigger{number(e, "ID"), text(e, "Name"), std::uint64_t(std::max(0, number(e, "CollectTick"))), number_or(e, "Order", 0)};
        };
        const auto child = [](const Element& e, std::string_view name) -> const Element* {
            for (const auto& c : e.children) if (c.name == name) return &c;
            return nullptr;
        };
        const auto required = [&](const Element& e, std::string_view name) -> const Element& {
            const auto* c = child(e, name);
            if (!c) fail("nhiệm vụ " + text(e, "Name") + " thiếu " + std::string(name));
            return *c;
        };
        const auto task_of = [&](const Element& e) {
            contracts::CampTask t;
            t.id = number(e, "ID");
            t.name = text(e, "Name");
            const int kind = number(e, "Type");
            if (kind < 1 || kind > int(CampTaskKind::unlucky) || t.name.empty()) fail("nhiệm vụ lạ, loại " + std::to_string(kind));
            t.kind = CampTaskKind(kind);
            t.chest = number_or(e, "Chest", 0);
            const auto after = text(e, "RequireTasks");
            for (const auto one : split(after, ';')) if (const auto id = as_int(one); id && *id > 0) t.after.push_back(*id);
            if (t.kind == CampTaskKind::collect || t.kind == CampTaskKind::give || t.kind == CampTaskKind::loot) {
                const auto& target = required(e, "Target");
                const auto items = text(target, "Items");
                for (const auto one : split(items, ';')) {
                    const auto p = split(one, '_');
                    const auto item = p.size() == 2 ? as_int(p[0]) : std::nullopt, count = p.size() == 2 ? as_int(p[1]) : std::nullopt;
                    if (!item || !count || *item <= 0 || *count <= 0) fail("Target Items sai: " + items);
                    t.items.emplace_back(*item, *count);
                }
                t.each_member = flag(&target, "RequireAllMembers");
            }
            const auto single = [&](const Element& c) { t.triggers.push_back(trigger(c)); t.spots.push_back(at(c)); };
            switch (t.kind) {
                case CampTaskKind::collect: {
                    const auto& points = required(e, "GrowPoints");
                    t.triggers.push_back(trigger(points));
                    each(points, "Position", [&](const Element& p) { t.spots.push_back(at(p)); });
                    if (t.items.size() != 1 || t.items.front().first != number(points, "ItemID")) fail("nhiệm vụ " + t.name + " cần món mà điểm hái không cho");
                    break;
                }
                case CampTaskKind::boss:
                    t.foes.push_back(foe(required(e, "Boss"), true));
                    for (const auto& g : e.children) if (g.name == "ChildBoss") t.guards.push_back(foe(g, false));
                    break;
                case CampTaskKind::loot: t.drop = number(required(e, "DropMonster"), "ID"); break;
                case CampTaskKind::summon:
                    single(required(e, "Trigger"));
                    each(required(e, "Monsters"), "Monster", [&](const Element& m) { t.foes.push_back(foe(m, false)); });
                    if (t.foes.empty()) fail("nhiệm vụ " + t.name + " không có quái");
                    break;
                case CampTaskKind::open: single(required(e, "Trigger")); break;
                case CampTaskKind::unlucky:
                    t.choices = number(required(e, "Config"), "Choices");
                    t.chest = number_or(required(e, "Config"), "UnluckyChest", 0);   // ai cũng được ít nhất rương này
                    if (t.choices < 1) fail("nhiệm vụ " + t.name + " không có số nào để chọn");
                    [[fallthrough]];
                case CampTaskKind::give:
                case CampTaskKind::guess: { const auto& n = required(e, "NPC"); t.npc = number(n, "ID"); t.at = at(n); break; }
                case CampTaskKind::escort: {
                    const auto& n = required(e, "MovingNPC");
                    t.npc = number(n, "ID"); t.at = at(n); t.to = {number(n, "ToPosX"), number(n, "ToPosY")}; t.radius = number(n, "Radius");
                    break;
                }
                case CampTaskKind::ordered:
                case CampTaskKind::together: {
                    const auto& group = required(e, "IndexTriggers");
                    each(group, "Position", [&](const Element& p) { t.spots.push_back(at(p)); });
                    each(group, "Trigger", [&](const Element& c) { t.triggers.push_back(trigger(c)); });
                    if (t.triggers.empty() || t.spots.size() < t.triggers.size()) fail("nhiệm vụ " + t.name + " thiếu cơ quan hoặc chỗ đặt");
                    if (t.kind == CampTaskKind::together) break;
                    // Đủ chỗ cho từng cơ quan thì server đặt theo thứ tự trong file: xếp lại cả hai theo Order.
                    std::vector<std::size_t> order(t.triggers.size());
                    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
                    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return t.triggers[a].order < t.triggers[b].order; });
                    const auto triggers = t.triggers;
                    const auto spots = t.spots;
                    std::set<std::string> names;
                    for (std::size_t i = 0; i < order.size(); ++i) {
                        t.triggers[i] = triggers[order[i]];
                        if (spots.size() == triggers.size()) t.spots[i] = spots[order[i]];
                        names.insert(t.triggers[i].name);
                    }
                    if (names.size() != triggers.size()) fail("nhiệm vụ " + t.name + " có hai cơ quan cùng tên, không biết thứ tự");
                    break;
                }
                case CampTaskKind::protect: {
                    const auto& group = required(e, "ProtectTriggers");
                    each(group, "Trigger", single);
                    t.fire = trigger(required(group, "HolyFire"));
                    break;
                }
            }
            if (t.kind != CampTaskKind::boss && t.kind != CampTaskKind::loot && !t.npc && (t.triggers.empty() || t.spots.empty())) fail("nhiệm vụ " + t.name + " không có gì để bấm");
            return t;
        };
        for (const auto& e : root.children) {
            if (e.name == "Condition") {
                out.min_level = number(e, "RequireLevel");
                out.min_members = number(e, "LimitMembers");
                out.rounds_per_day = number(e, "RoundsPerDay");
                out.main_awards = number_or(e, "MainAwardsPerWeek", 0);
                out.daily_silver = number_or(e, "DailySilverPerWeek", 0);
                continue;
            }
            if (e.name == "Chests") {
                for (const auto& c : e.children) if (c.name == "Chest") out.chests[number(c, "ID")] = text(c, "Name");
                continue;
            }
            const auto& config = required(e, "Config");
            contracts::CampEvent event;
            event.name = text(e, "Name");
            event.duration_ms = std::uint64_t(std::max(0, number(e, "Duration")));
            event.map = number(config, "MapID");
            event.enter = {number(config, "EnterPosX"), number(config, "EnterPosY")};
            for (const auto& a : e.children) {
                if (a.name != "Award") continue;
                const auto kind = text(a, "Kind");
                if (kind != "Main" && kind != "Daily") fail(event.name + " có thưởng loại lạ: " + kind);
                event.awards.push_back({kind == "Main", number(a, "MinLevel"), number64_or(a, "Exp"), number64_or(a, "Silver"), number_or(a, "Repute", 0)});
            }
            if (const auto* people = child(e, "NPCs")) for (const auto& n : people->children) if (n.name == "NPC")
                npcs.push_back({out.events.size(), number(n, "ID"), number_or(n, "ScriptID", 0), at(n), number(config, "OutMapID")});
            const auto* map = data.map(event.map);
            const auto stands = [&](contracts::Point p) {
                return map && p.x >= 0 && p.y >= 0 && p.x < map->width && p.y < map->height && map->walkable[std::size_t(p.x / map->cell) * std::size_t(map->rows) + std::size_t(p.y / map->cell)] == 1;
            };
            for (const auto& s : e.children) {
                if (s.name != "Stage") continue;
                contracts::CampStage stage;
                const auto place = [&](const char* name, int otherwise) { return number_or(s, name, number_or(config, name, otherwise)); };
                stage.revive = {place("RelivePosX", event.enter.x), place("RelivePosY", event.enter.y)};
                std::map<int, contracts::CampBarrier> barriers;   // theo TriggerID của cửa
                for (const auto& part : s.children) if (part.name == "Triggers") for (const auto& o : part.children)
                    if (o.name == "ObstacleTrigger" && number_or(o, "Radius", 0) > 0)
                        barriers[number(o, "TriggerID")] = {text(o, "Name"), at(o), number(o, "Radius"), {number(o, "BackX"), number(o, "BackY")}, {}, {}};
                for (const auto& part : s.children) {
                    if (part.name == "Triggers") for (const auto& k : part.children) if (k.name == "KeyTrigger")
                        if (const auto door = barriers.find(number(k, "ObstacleTriggerID")); door != barriers.end()) { door->second.key = trigger(k); door->second.key_at = at(k); }
                    if (part.name == "Tasks") for (const auto& t : part.children) if (t.name == "Task") stage.tasks.push_back(task_of(t));
                    if (part.name == "Monsters") for (const auto& m : part.children) if (m.name == "Monster") stage.foes.push_back(foe(m, false));
                    if (part.name == "Teleports") for (const auto& p : part.children) if (p.name == "Teleport")
                        stage.portals.push_back({at(p), {number(p, "ToPosX"), number(p, "ToPosY")}, flag(&p, "SpawnImmediate")});
                    if (part.name == "Triggers") for (const auto& p : part.children) if (p.name == "Trap") stage.traps.push_back({at(p), number(p, "Radius"), 0});
                }
                if (stage.tasks.empty()) fail(event.name + " có tầng không có nhiệm vụ");
                for (auto& [id, door] : barriers) {
                    if (!door.key.code || door.key.name.empty() || !stands(door.key_at)) fail(event.name + ": " + door.name + " không có cơ quan mở");
                    stage.barriers.push_back(std::move(door));
                }
                for (const auto& t : stage.tasks) {
                    auto spots = t.spots;
                    for (const auto& f : t.foes) spots.push_back(f.at);
                    if (t.npc) spots.push_back(t.at);
                    if (t.drop && std::none_of(stage.foes.begin(), stage.foes.end(), [&](const auto& f) { return f.monster == t.drop; })) fail(event.name + ", nhiệm vụ " + t.name + " cần quái mà tầng không có");
                    if (t.chest > 0 && !out.chests.contains(t.chest)) fail(event.name + ", nhiệm vụ " + t.name + " cho rương không có trong Chests");
                    if (!std::all_of(spots.begin(), spots.end(), stands)) fail(event.name + ", nhiệm vụ " + t.name + " có chỗ không đứng được");
                }
                event.stages.push_back(std::move(stage));
            }
            if (!event.duration_ms || event.stages.empty() || !stands(event.enter)) fail(event.name + " thiếu thời gian, tầng hoặc map");
            out.events.push_back(std::move(event));
        }
        if (out.min_level <= 0 || out.rounds_per_day <= 0 || out.events.empty()) fail("thiếu cấp, lượt hoặc phó bản");
        data.military_camp_def = std::move(out);
        data.camp_npcs = std::move(npcs);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Quân doanh\n";
    }
}

// Bạch Hổ Đường (KiemTheMobile#394). Cửa vào đọc sau, ở load_services.
void load_bai_hu_tang(Source& source, Data& data) {
    const std::string file = "Config/KT_GameEvents/BaiHuTang.xml", clock = "Config/KT_Activity/Activity.xml";
    if (!source.exists(file) || !source.exists(clock)) return;
    try {
        struct Times { std::vector<int> at; std::uint64_t length = 0; };
        std::map<int, Times> times;
        each(source.document(clock), "Activity", [&](const Element& e) {
            if (as_int(text(e, "Type")).value_or(0) != 1) return;   // Type 1: "HH;MM_HH;MM", mỗi ngày
            Times t;
            t.length = std::uint64_t(std::max(0, number_or(e, "DurationTicks", 0)));
            const auto written = text(e, "Time");
            for (const auto one : split(written, '_')) {
                const auto parts = split(one, ';');
                const auto hour = parts.size() == 2 ? as_int(parts[0]) : std::nullopt, minute = parts.size() == 2 ? as_int(parts[1]) : std::nullopt;
                if (!hour || !minute) return;
                t.at.push_back(*hour * 60 + *minute);
            }
            times[number_or(e, "ID", 0)] = std::move(t);
        });
        contracts::BaiHuDef out;
        for (const auto& part : source.document(file).children) {
            const auto activities = [&](auto&& each_one) {
                for (const auto& a : part.children)
                    if (a.name == "Activity") if (const auto t = times.find(number(a, "ActivityID")); t != times.end()) each_one(a, t->first, t->second);
            };
            if (part.name == "Prepare") activities([&](const Element&, int, const Times& t) { out.register_at = t.at; out.register_ms = t.length; });
            if (!part.name.starts_with("Round")) continue;
            const auto round = as_int(std::string_view(part.name).substr(5));
            if (!round) continue;
            activities([&](const Element& a, int id, const Times& t) {
                contracts::BaiHuStage stage;
                stage.round = *round;
                stage.level = number(a, "ActivityLevel");
                stage.starts = t.at;
                stage.duration_ms = t.length;
                // IDs="101_2660;106_2662": mỗi hoạt động một loại quái.
                const auto monster = [&](const Element& e) {
                    const auto ids = text(e, "IDs");
                    for (const auto one : split(ids, ';')) if (const auto p = split(one, '_'); p.size() == 2 && as_int(p[0]) == id) return as_int(p[1]).value_or(0);
                    return 0;
                };
                for (const auto& e : part.children) {
                    if (e.name == "Monsters") for (const auto& f : e.children)
                        if (const int code = f.name == "Monster" ? monster(f) : 0)
                            stage.foes.push_back({code, {number(f, "PosX"), number(f, "PosY")}, number(f, "BaseHP"), number(f, "HPIncreaseEachLevel"), false});
                    if (e.name == "Boss") if (const int code = monster(e)) {
                        stage.boss_after_ms = std::uint64_t(std::max(0, number(e, "SpawnAfter")));
                        const auto spots = text(e, "RandomPos");
                        for (const auto one : split(spots, ';'))
                            if (const auto p = split(one, '_'); p.size() == 2 && as_int(p[0]) && as_int(p[1]))
                                stage.foes.push_back({code, {*as_int(p[0]), *as_int(p[1])}, number(e, "BaseHP"), number(e, "HPIncreaseEachLevel"), true});
                    }
                    if (e.name == "Teleport") stage.exit = {number(e, "PosX"), number(e, "PosY")};
                }
                const auto maps = text(a, "MapIDs");
                for (const auto one : split(maps, ';')) if (const auto map = as_int(one)) {
                    auto here = stage;
                    here.map = *map;
                    for (const auto& e : part.children) for (const auto& m : e.children) {
                        if (m.name != "Map" || number(m, "FromMapID") != *map) continue;
                        if (e.name == "NextMapInfo") here.next_map = number(m, "NextMapID");
                        if (e.name == "OutMapInfo") here.out_map = number(m, "OutMapID");
                    }
                    out.stages.push_back(std::move(here));
                }
            });
        }
        if (out.register_at.empty() || !out.register_ms || out.stages.empty()) fail("thiếu giờ báo danh hoặc các tầng");
        for (const auto& s : out.stages)
            if (s.starts.empty() || !s.duration_ms || std::none_of(s.foes.begin(), s.foes.end(), [](const auto& f) { return f.boss; }))
                fail("tầng ở map " + std::to_string(s.map) + " thiếu giờ hoặc trùm");
        data.bai_hu_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Bạch Hổ Đường\n";
    }
}

// Tống Kim (KiemTheMobile#390, Battel_SongJin_Manager.cs:Setup): tên ba file nằm trong mã server, thứ tự là bậc. Thiếu file hoặc file sai thì bậc đó
// không có. Cửa báo danh, NPC nhận thưởng do load_services điền.
void load_song_jin(Source& source, Data& data) {
    constexpr const char* names[] = {"Low", "Mid", "High"};
    for (int tier = 1; tier <= 3; ++tier) {
        const std::string file = std::string("Config/KT_Battle/Battle_SongJin_") + names[tier - 1] + ".xml";
        if (!source.exists(file)) continue;
        try {
            const auto root = source.document(file);
            contracts::SongJinDef out;
            const auto seconds = [&](const char* key) {
                const int n = number(root, key);
                if (n <= 0) fail(std::string(key) + " = " + std::to_string(n) + " không hợp lệ");
                return std::uint64_t(n) * 1000;
            };
            out.tier = tier;
            out.map = number(root, "MapID");
            out.min_level = number(root, "MinLevel");
            out.max_level = number(root, "MaxLevel");
            out.register_ms = seconds("RegisterDualtion");
            out.fight_ms = seconds("BattleDualtion");
            out.award_ms = seconds("ReviceAwardDualtion");
            for (const auto& e : root.children) {
                if (e.name == "DayOfWeek") { if (const auto day = as_int(e.text)) out.days.push_back(*day); }
                else if (e.name == "OpenTime") out.opens.emplace_back(number(e, "Hours"), number(e, "Minute"));
                else if (e.name == "BattelAward") {
                    const int score = number(e, "Score");
                    if (score > 0 && (!out.award_points || score < out.award_points)) out.award_points = score;
                } else if (e.name == "BattelMonster") {
                    const bool general = text(e, "IsBoss") == "true";
                    const int reborn = number(e, "RebornTime");
                    // RebornTime tính bằng mili giây (Battle_SongJin.cs:CreateMonster), khác các mốc giờ ở thẻ gốc tính bằng giây.
                    out.foes.push_back({number(e, "ID"), {number(e, "PosX"), number(e, "PosY")}, number(e, "Camp"), general, std::uint64_t(std::max(reborn, 0))});
                }
            }
            if (out.map <= 0 || out.days.empty() || out.opens.empty()) fail("thiếu MapID, DayOfWeek hoặc OpenTime");
            std::sort(out.opens.begin(), out.opens.end());
            if (const auto gates = data.camp_gates.find(out.map); gates != data.camp_gates.end()) out.gates = gates->second;
            data.song_jin_defs.push_back(std::move(out));
        } catch (const std::exception& e) {
            std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có trận này\n";
        }
    }
}

// Đoán hoa đăng (KiemTheMobile#393).
void load_lantern(Source& source, Data& data) {
    constexpr int kStart = 301;   // KnowledgeChallenge_ActivityScript.cs:Begin: 300 báo trước, 301 bắt đầu, 302 kết thúc
    const std::string file = "Config/KT_GameEvents/KnowledgeChallenge.xml", clock = "Config/KT_Activity/Activity.xml";
    if (!source.exists(file) || !source.exists(clock)) return;
    try {
        contracts::LanternDef out;
        each(source.document(clock), "Activity", [&](const Element& e) {
            if (number_or(e, "ID", 0) != kStart || number_or(e, "Type", 0) != 2) return;   // Type 2: "thứ;HH;MM_thứ;HH;MM", DayOfWeek của .NET: 0 là Chủ nhật
            const auto written = text(e, "Time");
            for (const auto one : split(written, '_')) {
                const auto parts = split(one, ';');
                if (parts.size() != 3) continue;
                const auto day = as_int(parts[0]), hour = as_int(parts[1]), minute = as_int(parts[2]);
                if (day && hour && minute) out.opens.emplace_back(*day == 0 ? 7 : *day, *hour * 60 + *minute);
            }
            out.open_ms = std::uint64_t(std::max(0, number_or(e, "DurationTicks", 0)));
        });
        for (const auto& part : source.document(file).children) {
            if (part.name == "Config") out.min_level = number(part, "LimitLevel");
            if (part.name == "Questions")
                for (const auto& q : part.children)
                    if (q.name == "Question") out.questions.push_back({std::string(text(q, "Content")), std::string(text(q, "RightAnswer")), {std::string(text(q, "OtherAnswer_1")), std::string(text(q, "OtherAnswer_2")), std::string(text(q, "OtherAnswer_3"))}});
            if (part.name != "Event") continue;
            for (const auto& e : part.children) {
                if (e.name == "Config") {
                    out.questions_per_day = number(e, "MaxQuestions");
                    out.stand_ms = std::uint64_t(std::max(0, number(e, "NPCStandDuration")));
                    out.gap_ms = std::uint64_t(std::max(0, number(e, "DelayTicksEachQuestion")));
                } else if (e.name == "NPC") {
                    out.npc = number(e, "NPCID");
                    out.walker = number(e, "MonsterID");
                    for (const auto& v : e.children) {
                        if (v.name != "VillagePosition") continue;
                        auto& spots = out.spots[number(v, "MapID")];
                        const auto written = text(v, "Positions");
                        for (const auto one : split(written, ';'))
                            if (const auto p = split(one, '_'); p.size() == 2 && as_int(p[0]) && as_int(p[1])) spots.push_back({*as_int(p[0]), *as_int(p[1])});
                    }
                }
            }
        }
        std::erase_if(out.spots, [&](const auto& v) { return v.second.empty() || !data.map(v.first); });
        if (out.opens.empty() || !out.open_ms || out.questions_per_day <= 0 || out.npc <= 0 || out.spots.empty()) fail("thiếu giờ mở, MaxQuestions, NPCID hoặc VillagePosition");
        data.lantern_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Đoán hoa đăng\n";
    }
}

// Thương Hội (KiemTheMobile#388): điều kiện, số lượt, mốc thưởng.
void load_firm(Source& source, Data& data) {
    const std::string file = "Config/KT_Task/FirmTask.xml";
    if (!source.exists(file)) return;
    try {
        contracts::FirmDef out;
        each(source.document(file), "FirmTask", [&](const Element& root) {
            out.min_level = number(root, "MinLevel");
            out.min_prestige = number(root, "MinPrestige");
            out.week_limit = number(root, "WeekLimit");
            for (const auto& m : root.children) if (m.name == "Milestone")
                out.milestones.push_back({number(m, "Count"), std::max(number_or(m, "ItemID", 0), 0), std::max(number_or(m, "ItemNumber", 0), 0)});
        });
        if (out.week_limit <= 0) fail("thiếu WeekLimit");
        std::sort(out.milestones.begin(), out.milestones.end(), [](const auto& a, const auto& b) { return a.count < b.count; });
        data.firm_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Thương Hội\n";
    }
}
// Nguồn của món phải nộp: quái rơi (ItemDropManager.GetDropItem: dòng đầu tiên của quái trong MapDropProfile.xml, rồi bảng rơi trong DropBuild.xml)
// và rương ngẫu nhiên. File thiếu hoặc sai thì món đó coi như không có nguồn.
void load_firm_sources(Source& source, Data& data) {
    if (!data.firm_def) return;
    std::set<int> wanted;
    for (const auto& [id, q] : data.quests)
        if (q.kind == int(contracts::QuestKind::firm) && q.target == QuestTarget::transfer_item) for (const auto& t : q.target_items) wanted.insert(t.item);
    if (wanted.empty()) return;
    const std::string tables = "Config/KT_Drop/DropBuild.xml", owners = "Config/KT_Drop/MapDropProfile.xml", boxes = "Config/KT_Item/KT_ConfigRandomBox.xml";
    const auto warn = [](const std::string& file, const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như món nộp Thương Hội không có nguồn ở đây\n";
    };
    if (source.exists(tables) && source.exists(owners)) try {
        std::map<std::string, std::set<int>> holds;
        each(source.document(tables), "DropProfile", [&](const Element& e) {
            if (const int item = number_or(e, "ItemID", 0); wanted.contains(item) && number_or(e, "Rate", 0) > 0) holds[text(e, "DropProfileID")].insert(item);
        });
        std::map<int, std::string> first;
        each(source.document(owners), "MapDropInfo", [&](const Element& e) { first.try_emplace(number(e, "MonsterID"), text(e, "DropProfile")); });
        std::map<int, std::vector<int>> out;
        for (const auto& [monster, profile] : first) if (const auto it = holds.find(profile); it != holds.end()) for (const int item : it->second) out[item].push_back(monster);
        data.item_droppers = std::move(out);
    } catch (const std::exception& e) { warn(tables, e); }
    if (source.exists(boxes)) try {
        std::map<int, std::set<int>> inside;   // IDBox -> món mở ra được
        each(source.document(boxes), "Boxs", [&](const Element& box) {
            for (const auto& e : box.children)
                if (e.name == "Items" && number_or(e, "Type", -1) == 0 && number_or(e, "Rate", 0) > 0 && wanted.contains(number_or(e, "ItemID", 0))) inside[number(box, "IDBox")].insert(number(e, "ItemID"));
        });
        std::map<int, std::vector<int>> out;
        for (const auto& [id, item] : data.item_defs) if (item.random_box.free_slots > 0)
            if (const auto it = inside.find(int(item.value)); it != inside.end()) for (const int x : it->second) out[x].push_back(id);
        data.item_boxes = std::move(out);
    } catch (const std::exception& e) { warn(boxes, e); }
}

// Tần Lăng (KiemTheMobile#397). Tầng của Relive rồi tới các tầng sau nó trong file. NPC vào và NPC ra điền sau, trong load_services.
void load_emperor_tomb(Source& source, Data& data) {
    constexpr int kOpen = 400, kClose = 402;   // mã viết cứng ở EmperorTomb_ActivityScript.cs và GameMapEventsManager
    const std::string file = "Config/KT_GameEvents/EmperorTomb.xml", clock = "Config/KT_Activity/Activity.xml";
    if (!source.exists(file) || !source.exists(clock)) return;
    try {
        contracts::EmperorTombDef out;
        std::optional<int> opens, closes;
        each(source.document(clock), "Activity", [&](const Element& e) {
            const int id = number_or(e, "ID", 0);
            if ((id != kOpen && id != kClose) || as_int(text(e, "Type")).value_or(0) != 1) return;   // Type 1: "HH;MM", mỗi ngày
            const auto written = text(e, "Time");
            const auto parts = split(written, ';');
            const auto hour = parts.size() == 2 ? as_int(parts[0]) : std::nullopt, minute = parts.size() == 2 ? as_int(parts[1]) : std::nullopt;
            if (!hour || !minute || *hour < 0 || *hour > 23 || *minute < 0 || *minute > 59) return;
            (id == kOpen ? opens : closes) = *hour * 60 + *minute;
            if (id == kOpen) out.open_ms = std::uint64_t(std::max(0, number_or(e, "DurationTicks", 0)));
        });
        if (!opens || !out.open_ms) fail("thiếu giờ mở (Activity " + std::to_string(kOpen) + ")");
        out.opens_at = *opens;
        if (closes && *closes != *opens) out.open_ms = std::min(out.open_ms, std::uint64_t((*closes - *opens + 1440) % 1440) * 60000);
        const auto& root = source.document(file);
        for (const auto& part : root.children) {
            if (part.name == "Config") {
                out.min_level = number(part, "LimitLevel");
                out.duration_ms = std::uint64_t(std::max(0, number(part, "DurationPerDay")));
                out.monster_level = number(part, "MonsterLevel");
                out.pearl = number_or(part, "NightPearlItemID", 0);
            }
            if (part.name == "Event") for (const auto& e : part.children) if (e.name == "Relive") {
                out.map = number(e, "MapID");
                out.enter = {number(e, "PosX"), number(e, "PosY")};
            }
        }
        std::vector<Data::TombNpc> npcs;
        each(root, "Stage", [&](const Element& e) {
            const int map = number(e, "MapID");
            if (!out.map || (out.stages.empty() && map != out.map)) return;
            const bool first = out.stages.empty();
            contracts::EmperorTombStage stage;
            stage.map = map;
            stage.pearls = std::max(0, number_or(e, "RequireNightPearl", 0));
            const auto foe = [&](const Element& f, bool boss) {
                stage.foes.push_back({number(f, "ID"), {number(f, "PosX"), number(f, "PosY")}, number(f, "BaseHP"), number(f, "HPIncreaseEachLevel"), boss});
            };
            for (const auto& group : e.children) {
                if (first && group.name == "SafeZones") for (const auto& z : group.children) if (z.name == "Zone") out.safe.push_back({{number(z, "PosX"), number(z, "PosY")}, number(z, "Radius"), 0});
                if (first && group.name == "NPCs") for (const auto& n : group.children) if (n.name == "NPC") npcs.push_back({number(n, "ID"), number_or(n, "ScriptID", 0), {number(n, "PosX"), number(n, "PosY")}});
                if (group.name == "Monsters") for (const auto& m : group.children) if (m.name == "Monster") {
                    foe(m, false);
                    if (const auto again = std::uint64_t(std::max(0, number_or(m, "RespawnTicks", 0))); again && (!stage.respawn_ms || again < stage.respawn_ms)) stage.respawn_ms = again;
                }
            }
            each(e, "Boss", [&](const Element& b) { foe(b, true); });   // trùm nhỏ (mọi chỗ có thể ra) và trùm giờ cố định
            each(e, "Teleport", [&](const Element& t) {
                if (!t.attributes.empty()) stage.gates.push_back({{number(t, "PosX"), number(t, "PosY")}, number(t, "ToMapID"), {number(t, "ToPosX"), number(t, "ToPosY")}});
            });
            out.stages.push_back(std::move(stage));
        });
        for (std::size_t i = 0; i < out.stages.size(); ++i) {
            const auto& stage = out.stages[i];
            const bool mobs = std::any_of(stage.foes.begin(), stage.foes.end(), [](const auto& f) { return !f.boss; });
            const bool up = !i || std::any_of(out.stages[i - 1].gates.begin(), out.stages[i - 1].gates.end(), [&](const auto& g) { return g.to_map == stage.map; });
            if (data.map(stage.map) && mobs && up) continue;
            if (i) std::cerr << "gamedata=WARN file=" << file << " tầng " << i + 1 << " thiếu map, quái hoặc cổng lên; bỏ từ tầng đó\n";
            out.stages.resize(i);
        }
        if (out.min_level <= 0 || !out.duration_ms || out.stages.empty()) fail("thiếu cấp, thời gian mỗi ngày, map hoặc quái của tầng đầu");
        data.emperor_tomb_def = std::move(out);
        data.tomb_npcs = std::move(npcs);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Tần Lăng\n";
    }
}

// Thi đấu môn phái (KiemTheMobile#391). Cửa báo danh điền sau, trong load_services.
void load_faction_battle(Source& source, Data& data) {
    const std::string file = "Config/KT_Battle/Faction_Battle.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::FactionBattleDef out;
        out.min_level = number(root, "MIN_LEVEL");
        out.max_players = number(root, "MAX_ATTEND_PLAYER");
        for (const auto& e : root.children) {
            if (e.name == "OPEN_WEEK_DATE") { if (const auto day = as_int(e.text)) out.days.push_back(*day); }
            else if (e.name == "TimeBattle") out.open = {number(e, "Hours"), number(e, "Minute")};
            else if (e.name == "PVPRandomRevice") out.spawns.push_back({number(e, "X"), number(e, "Y")});
            else if (e.name == "MapFactionList") out.maps[number(e, "FactionID")] = number(e, "MapId");
            else if (e.name == "TimeAct") {
                out.register_ms = std::uint64_t(std::max(number(e, "SIGN_UP_DULATION"), 0)) * 1000;
                out.award_ms = std::uint64_t(std::max(number(e, "REVICE_AWARD"), 0)) * 1000;
            }
        }
        if (out.days.empty() || out.maps.empty() || out.open.first < 0 || !out.register_ms || !out.award_ms)
            fail("thiếu OPEN_WEEK_DATE, MapFactionList, TimeBattle hoặc TimeAct");
        data.faction_battle_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có thi đấu môn phái\n";
    }
}

// Tranh đoạt lãnh thổ (KiemTheMobile#398).
void load_guild_war(Source& source, Data& data) {
    const std::string file = "Config/KT_Battle/GuildWarConfig.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        contracts::GuildWarDef out;
        const auto usable = [&](int map) { const auto it = data.maps.find(map); return it != data.maps.end() && !it->second.copy_scene; };
        for (const auto& e : root.children) {
            if (e.name == "DayOfWeek") { if (const auto day = as_int(e.text)) out.days.push_back(*day); }
            else if (e.name == "OpenTime") out.open = {number(e, "Hours"), number(e, "Minute")};
            else if (e.name == "Activity") {
                const auto ms = [&](const char* key) { return std::uint64_t(std::max(number(e, key), 0)) * 1000; };
                out.register_ms = ms("SIGN_UP_DULATION"); out.war_ms = ms("WAR_DULATION"); out.last_ms = ms("WAR_STOP"); out.award_ms = ms("WAR_CLEAR");
            } else if (e.name == "NearMapConfig") {
                auto& near = out.near[number(e, "MapId")];
                for (const auto& n : e.children) if (n.name == "NearMap") if (const auto map = as_int(n.text)) near.push_back(*map);
            } else if (e.name == "WarMapConfigs") {
                contracts::GuildWarLand land;
                land.map = number(e, "MapID");
                land.fight_map = std::max(number(e, "FightMapID"), 0);
                if (!land.fight_map) land.fight_map = land.map;
                land.name = text(e, "MapName");
                for (const auto& o : e.children) {
                    if (o.name != "ObjectPostion" || text(o, "IsMonster") != "false") continue;
                    land.pillar = number(o, "ID");
                    land.pillars.push_back({number(o, "Posx"), number(o, "PosY")});
                }
                // Server lấy dòng đầu tiên của mỗi mã; đất có map không nạp thì không đánh được.
                if (usable(land.map) && usable(land.fight_map) && !land.pillars.empty() &&
                    std::none_of(out.lands.begin(), out.lands.end(), [&](const auto& l) { return l.map == land.map; })) out.lands.push_back(std::move(land));
            }
        }
        if (out.lands.empty() || out.days.empty() || out.open.first < 0 || !out.register_ms || out.war_ms <= out.last_ms || !out.award_ms)
            fail("thiếu WarMapConfigs, DayOfWeek, OpenTime hoặc Activity");
        data.guild_war_def = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không có Tranh đoạt lãnh thổ\n";
    }
}

// Dịch vụ từ LuaScripts: npcs.xml@ScriptID / ItemDef::script -> ScriptIndex.xml -> file Lua (AGENTS.md): vào phái,
// cửa hàng, sửa đồ, dã luyện, dùng vật phẩm (lua.hpp) và dịch chuyển (travel.hpp). Mỗi file Lua đọc một lần.
void load_services(Source& source, std::vector<NpcScript> npcs, const ItemCatalog& catalog, Data& data) {
    if (!source.exists(lua_root + "ScriptIndex.xml")) return;
    std::map<int, std::string> index;
    each(source.document(lua_root + "ScriptIndex.xml"), "Script", [&](const Element& e) {
        const auto id = as_int(text(e, "ID"));
        if (!id || *id <= 0) return;
        if (auto file = script_file(text(e, "Dir"))) index.emplace(*id, std::move(*file));
    });
    // Bảng hằng của ScriptGlobal.lua đọc một lần, dùng cho phái theo map (B3) và bảng đích Xa Phu (travel).
    lua::Tables globals;
    if (source.exists(lua_root + "ScriptGlobal.lua")) globals = lua::tables(source.read(lua_root + "ScriptGlobal.lua"));
    const auto faction_of_map = lua::faction_by_map(globals);
    const auto items = item_scripts(data);
    std::sort(npcs.begin(), npcs.end());
    npcs.erase(std::unique(npcs.begin(), npcs.end()), npcs.end());

    // Đọc mỗi file Lua được trỏ tới một lần, theo thứ tự ScriptID (SHA cố định).
    std::set<int> used;
    for (const auto& n : npcs) used.insert(n.script);
    for (const auto& [item, script] : items) used.insert(script);
    if (data.emperor_tomb_def) for (const auto& n : data.tomb_npcs) if (n.script > 0) used.insert(n.script);
    if (data.military_camp_def) for (const auto& n : data.camp_npcs) if (n.script > 0) used.insert(n.script);
    std::map<std::string, std::string> sources;
    for (const int script : used)
        if (const auto it = index.find(script); it != index.end() && !sources.contains(it->second) && source.exists(it->second))
            sources.emplace(it->second, source.read(it->second));

    std::map<std::pair<int, bool>, std::vector<lua::Action>> analyzed;
    const auto actions = [&](int script, bool item) -> const std::vector<lua::Action>& {
        auto [it, fresh] = analyzed.try_emplace({script, item});
        if (fresh)
            if (const auto file = index.find(script); file != index.end())
                if (const auto text = sources.find(file->second); text != sources.end())
                    it->second = lua::analyze(text->second, item ? "OnUse" : "OnOpen");
        return it->second;
    };
    const auto add = [&](const lua::Action& a, int script, int npc, int map, int item) {
        NpcService s;
        s.kind = a.kind;
        s.script = script;
        s.npc = npc;
        s.map = map;
        s.item = item;
        s.selections = a.selections;
        s.shop = a.shop;
        s.min_level = a.min_level;
        s.free_slots = a.free_slots;
        if (a.kind == NpcServiceKind::shop) s.faction = a.faction;
        if (a.kind == NpcServiceKind::join_faction) {
            switch (a.faction_from) {
            case lua::Action::FactionFrom::fixed: s.faction = a.faction; break;
            case lua::Action::FactionFrom::chosen: s.faction_selection_base = a.faction_selection_base; break;
            case lua::Action::FactionFrom::by_map: {
                const auto f = faction_of_map.find(map);
                if (item || f == faction_of_map.end()) return;   // map không có trong bảng phái: không phải dịch vụ
                s.faction = f->second;
                break;
            }
            }
        }
        data.service_list.push_back(std::move(s));
    };
    for (const auto& n : npcs)
        for (const auto& a : actions(n.script, false)) add(a, n.script, n.npc, n.map, 0);
    const auto boxes = load_random_boxes(source, data);
    for (const auto& [item, script] : items) {
        for (const auto& a : actions(script, true)) add(a, script, 0, 0, item);
        if (const auto file = index.find(script); file != index.end())
            if (const auto text = sources.find(file->second); text != sources.end()) load_item_use(item, text->second, catalog, boxes, data);
    }

    // Dịch chuyển bằng NPC (contract đi đường an toàn): nhánh player:ChangeScene theo map đặt NPC (travel.hpp). Mỗi
    // (NPC, map) một bộ dịch vụ, mỗi đích một phần tử (lựa chọn đầu tiên theo thứ tự hội thoại). Đích phải là map đã
    // nạp, không phải phụ bản, khác map đặt NPC.
    std::map<std::pair<int, int>, std::vector<travel::Hop>> hops_of;    // (script, map đặt NPC)
    std::set<std::tuple<int, int, int>> done;                           // (map, npc, script)
    for (const auto& n : npcs) {
        if (!done.insert({n.map, n.npc, n.script}).second) continue;
        const auto file = index.find(n.script);
        if (file == index.end()) continue;
        const auto text = sources.find(file->second);
        if (text == sources.end()) continue;
        auto [hops, fresh] = hops_of.try_emplace({n.script, n.map});
        if (fresh) hops->second = travel::analyze(text->second, n.map, globals);
        std::set<int> reached;
        for (const auto& hop : hops->second) {
            const auto to = data.maps.find(hop.to_map);
            if (to == data.maps.end() || to->second.copy_scene || hop.to_map == n.map || !reached.insert(hop.to_map).second) continue;
            NpcService s;
            s.kind = NpcServiceKind::travel;
            s.script = n.script;
            s.npc = n.npc;
            s.map = n.map;
            s.selections = hop.selections;
            s.to_map = hop.to_map;
            s.arrive = hop.arrive;
            s.price = hop.price;
            s.currency = hop.currency;
            data.service_list.push_back(std::move(s));
        }
    }

    // NPC vào Du Long Các: NPC đầu tiên có script mở được sự kiện (KiemTheMobile#389). Không có thì coi như server không có Du Long Các.
    if (data.you_long_def) {
        auto& duel = *data.you_long_def;
        for (const auto& n : npcs) {
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            const auto entry = travel::event_entry(text->second, n.map, globals, "YouLong_Begin");
            const auto choice = entry.selections.find(0);
            if (choice == entry.selections.end()) continue;
            duel.entry_npc = n.npc;
            duel.entry_selection = choice->second;
            break;
        }
        if (duel.entry_npc <= 0) data.you_long_def.reset();
    }

    // NPC mở Bí Cảnh: map có mã nhỏ nhất, để mọi bot tự chọn cùng một chỗ hẹn (KiemTheMobile#392).
    if (data.mi_jing_def) {
        auto& def = *data.mi_jing_def;
        for (const auto& n : npcs) {
            const auto map = data.maps.find(n.map);
            if (map == data.maps.end() || map->second.copy_scene || (def.gate_map && std::pair(def.gate_map, def.gate_npc) <= std::pair(n.map, n.npc))) continue;
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            auto path = travel::event_path(text->second, n.map, globals, "MiJing_Begin");
            if (path.empty()) continue;
            def.gate_map = n.map;
            def.gate_npc = n.npc;
            def.selections = std::move(path);
        }
    }

    // NPC mở Vượt ải gia tộc: chọn chỗ hẹn như Bí Cảnh (KiemTheMobile#395).
    if (data.family_fuben_def) {
        auto& def = *data.family_fuben_def;
        for (const auto& n : npcs) {
            const auto map = data.maps.find(n.map);
            if (map == data.maps.end() || map->second.copy_scene || (def.gate_map && std::pair(def.gate_map, def.gate_npc) <= std::pair(n.map, n.npc))) continue;
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            auto path = travel::event_path(text->second, n.map, globals, "FamilyFuBen_Begin");
            const auto spots = data.npcs(n.npc);
            const auto spot = std::find_if(spots.begin(), spots.end(), [&](const auto& s) { return s.map == n.map; });
            if (path.empty() || spot == spots.end()) continue;
            def.gate_map = n.map;
            def.gate_npc = n.npc;
            def.gate = spot->at;
            def.selections = std::move(path);
        }
        if (!def.gate_map) {
            std::cerr << "gamedata=WARN không đọc được NPC mở Vượt ải gia tộc; coi như server không có\n";
            data.family_fuben_def.reset();
        }
    }

    // NPC mở Quân doanh: chọn chỗ hẹn như Bí Cảnh; số truyền cho sự kiện là thứ tự phó bản trong file (KiemTheMobile#396). NPC trong phó bản đưa ra ngoài: chỉ là Xa Phu, chọn đích là chỗ
    // server vốn đưa ra, không có thì đích đầu tiên.
    if (data.military_camp_def) {
        auto& def = *data.military_camp_def;
        for (const auto& n : npcs) {
            const auto map = data.maps.find(n.map);
            if (map == data.maps.end() || map->second.copy_scene || (def.gate_map && std::pair(def.gate_map, def.gate_npc) <= std::pair(n.map, n.npc))) continue;
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            const auto choices = travel::event_choices(text->second, n.map, globals, "MilitaryCamp_Begin");
            const auto spots = data.npcs(n.npc);
            const auto spot = std::find_if(spots.begin(), spots.end(), [&](const auto& s) { return s.map == n.map; });
            if (choices.size() != def.events.size() || spot == spots.end()) continue;
            if (std::size_t i = 0; std::any_of(choices.begin(), choices.end(), [&](const auto& c) { return c.first != int(i++); })) continue;
            def.gate_map = n.map;
            def.gate_npc = n.npc;
            def.gate = spot->at;
            for (const auto& [event, choice] : choices) def.events[std::size_t(event)].selections = {choice};
        }
        for (const auto& n : data.camp_npcs) {
            auto& event = def.events[n.event];
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            for (const auto& hop : travel::analyze(text->second, event.map, globals)) {
                const auto to = data.maps.find(hop.to_map);
                if (hop.price > 0 || hop.to_map == event.map || to == data.maps.end() || to->second.copy_scene || (!event.leave.empty() && hop.to_map != n.out)) continue;
                event.leave_npc = n.npc;
                event.leave_at = n.at;
                event.leave = hop.selections;
            }
        }
        if (!def.gate_map) {
            std::cerr << "gamedata=WARN không đọc được NPC mở Quân doanh; coi như server không có\n";
            data.military_camp_def.reset();
        }
    }

    // Cửa Bạch Hổ Đường: NPC có script hỏi "hôm nay đã đi chưa" (KiemTheMobile#394). Không đọc được cửa nào thì coi như server không có.
    if (data.bai_hu_def) {
        auto& def = *data.bai_hu_def;
        for (const auto& n : npcs) {
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end() || text->second.find("EventManager.BaiHuTang_HasCompletedToday") == std::string::npos) continue;
            const auto gate = travel::level_gate(text->second, n.map);
            if (!gate || std::none_of(def.stages.begin(), def.stages.end(), [&](const auto& s) { return s.map == gate->to_map; })) continue;
            def.doors.push_back({n.map, n.npc, {gate->selection}, gate->to_map, gate->min_level, gate->max_level});
        }
        if (def.doors.empty()) {
            std::cerr << "gamedata=WARN không đọc được cửa Bạch Hổ Đường; coi như server không có\n";
            data.bai_hu_def.reset();
        }
    }

    // NPC vào và NPC ra Tần Lăng (KiemTheMobile#397). Thiếu một trong hai thì coi như server không có: vào mà không ra được là kẹt tới hết giờ.
    if (data.emperor_tomb_def) {
        auto& def = *data.emperor_tomb_def;
        const auto script_text = [&](int script) -> const std::string* {
            const auto file = index.find(script);
            const auto found = file == index.end() ? sources.end() : sources.find(file->second);
            return found == sources.end() ? nullptr : &found->second;
        };
        for (const auto& n : npcs) {
            const auto map = data.maps.find(n.map);
            const auto* text = script_text(n.script);
            if (!text || map == data.maps.end() || map->second.copy_scene || n.map == def.map) continue;
            const auto path = travel::event_path(*text, n.map, globals, "EmperorTomb_MoveToMap");
            if (!path.empty()) for (const auto& s : data.npcs(n.npc)) if (s.map == n.map) def.doors.push_back({n.map, n.npc, s.at, path, def.map});
        }
        for (const auto& n : data.tomb_npcs) {
            const auto* text = script_text(n.script);
            if (!text) continue;
            for (const auto& hop : travel::analyze(*text, def.map, globals)) {
                const auto to = data.maps.find(hop.to_map);
                if (hop.price > 0 || hop.to_map == def.map || to == data.maps.end() || to->second.copy_scene) continue;
                const auto near = [&](int map) { return std::any_of(def.doors.begin(), def.doors.end(), [&](const auto& d) { return d.map == map; }); };
                if (!def.exit.npc || (!near(def.exit.to_map) && near(hop.to_map))) def.exit = {def.map, n.npc, n.at, hop.selections, hop.to_map};
            }
        }
        if (def.doors.empty() || !def.exit.npc) {
            std::cerr << "gamedata=WARN không đọc được NPC " << (def.doors.empty() ? "vào" : "ra") << " Tần Lăng; coi như server không có\n";
            data.emperor_tomb_def.reset();
        }
    }

    // Chưởng môn mở thi đấu môn phái (KiemTheMobile#391): phái là phái của map NPC đứng.
    if (data.faction_battle_def)
        for (const auto& n : npcs) {
            const auto faction = faction_of_map.find(n.map);
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (faction == faction_of_map.end() || text == sources.end()) continue;
            if (auto path = travel::faction_battle_path(text->second, n.map, globals); !path.empty())
                data.faction_battle_def->doors.push_back({n.npc, n.map, faction->second, std::move(path)});
        }

    // Quan Lãnh Thổ (KiemTheMobile#398).
    if (data.guild_war_def) {
        auto& def = *data.guild_war_def;
        for (const auto& n : npcs) {
            const auto map = data.maps.find(n.map);
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end() || map == data.maps.end() || map->second.copy_scene) continue;
            const auto choices = travel::call_choices(text->second, n.map, globals, "Player", "NpcGuildWarBattle");
            if (choices.empty() || (!def.selections.empty() && def.selections != choices)) continue;
            for (const auto& s : data.npcs(n.npc)) if (s.map == n.map) { def.selections = choices; def.clerks.push_back({n.map, n.npc, s.at}); break; }
        }
    }

    // Cửa báo danh và NPC nhận thưởng Tống Kim (KiemTheMobile#390).
    if (!data.song_jin_defs.empty()) {
        constexpr int award_script = 5000;                     // NPC nhận thưởng: ScriptID viết cứng trong mã server (NPCDialog của Tống Kim)
        constexpr std::pair<const char*, int> sides[] = {{"TONG", 10}, {"KIM", 20}};   // Battel_SongJin_Manager: tên phe trong Lua -> Camp
        std::map<std::string, std::vector<std::pair<int, std::map<int, int>>>> read;   // mỗi file đọc một lần
        for (const auto& n : npcs) {
            const auto file = index.find(n.script);
            const auto text = file == index.end() ? sources.end() : sources.find(file->second);
            if (text == sources.end()) continue;
            auto [it, fresh] = read.try_emplace(file->second);
            if (fresh)
                for (const auto& [side, camp] : sides)
                    if (auto doors = travel::battle_doors(text->second, n.map, globals, side); !doors.empty()) it->second.emplace_back(camp, std::move(doors));
            for (const auto& [camp, doors] : it->second)
                for (auto& def : data.song_jin_defs)
                    if (const auto door = doors.find(def.tier); door != doors.end()) def.doors.push_back({n.npc, n.map, camp, door->second});
        }
        const auto far = [](contracts::Point a, contracts::Point b) {
            return std::int64_t(a.x - b.x) * (a.x - b.x) + std::int64_t(a.y - b.y) * (a.y - b.y);
        };
        std::set<int> clerks;
        for (const auto& n : npcs) if (n.script == award_script) clerks.insert(n.npc);
        for (auto& def : data.song_jin_defs)
            for (const int npc : clerks) {
                const auto [from, to] = data.npc_spots.equal_range(npc);
                for (auto it = from; it != to; ++it) {
                    if (it->second.map != def.map || def.gates.empty()) continue;
                    const auto side = std::min_element(def.gates.begin(), def.gates.end(), [&](const auto& a, const auto& b) {
                        return far(a.second.at, it->second.at) < far(b.second.at, it->second.at); });
                    def.clerks[side->first].push_back(it->second.at);
                }
            }
    }

    // NPC ghi danh Tiêu Dao Cốc: NPC đầu tiên ở map báo danh có script mở được sự kiện (KiemTheMobile#387).
    if (!data.xoyo_def) return;
    auto& xoyo = *data.xoyo_def;
    for (const auto& n : npcs) {
        if (n.map != xoyo.register_map) continue;
        const auto file = index.find(n.script);
        const auto text = file == index.end() ? sources.end() : sources.find(file->second);
        if (text == sources.end()) continue;
        auto entry = travel::event_entry(text->second, n.map, globals, "XoYo_Begin");
        if (entry.selections.empty()) continue;
        xoyo.register_npc = n.npc;
        xoyo.selections = std::move(entry.selections);
        xoyo.open_hours = std::move(entry.open_hours);
        break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// B4: vật phẩm, cửa hàng, giá trị trang bị, chế đồ, điểm hồi sinh. Thiếu file thì phần đó rỗng, không phải lỗi.

// Số nguyên 64 bit không bắt buộc: thiếu thì fallback, có mà sai thì lỗi.
std::int64_t number64_or(const Element& element, std::string_view key, std::int64_t fallback) {
    const auto* raw = element.attribute(key);
    if (!raw || raw->empty()) return fallback;
    const auto value = as_int64(*raw);
    if (!value) fail("thẻ " + element.name + " sai số " + std::string(key));
    return *value;
}

// bool của XmlSerializer: "true"/"false"/"1"/"0"; thiếu thì fallback, giá trị khác là lỗi như server.
bool boolean_or(const Element& element, std::string_view key, bool fallback) {
    const auto* raw = element.attribute(key);
    if (!raw || raw->empty()) return fallback;
    if (*raw == "true" || *raw == "1") return true;
    if (*raw == "false" || *raw == "0") return false;
    fail("thẻ " + element.name + " sai bool " + std::string(key));
}

// Danh mục vật phẩm đúng thứ tự ItemManager.ItemSetup của server Linux (KiemThe/Core/Item/ItemManager.cs:40-90, 674-760).
// Đây là danh sách file server nạp (code server), không phải danh sách vật phẩm duyệt tay.
constexpr const char* item_files[] = {
    "BasicItem/amulet.xml", "BasicItem/armor.xml", "BasicItem/belt.xml", "BasicItem/book.xml", "BasicItem/boots.xml",
    "BasicItem/chop.xml", "BasicItem/cuff.xml", "BasicItem/helm.xml", "BasicItem/horse.xml", "BasicItem/mantle.xml",
    "BasicItem/meleeweapon.xml", "BasicItem/necklace.xml", "BasicItem/pendant.xml", "BasicItem/rangeweapon.xml",
    "BasicItem/ring.xml", "BasicItem/signet.xml", "BasicItem/zhen.xml",
    "Crafting/amulet.xml", "Crafting/armor.xml", "Crafting/belt.xml", "Crafting/boots.xml", "Crafting/cuff.xml",
    "Crafting/helm.xml", "Crafting/meleeweapon.xml", "Crafting/necklace.xml", "Crafting/pendant.xml",
    "Crafting/rangeweapon.xml", "Crafting/ring.xml",
    "SetItem/greenequip.xml",
    "Other/medicine.xml", "Other/scriptitem.xml", "Other/stuffitem.xml", "Other/taskquest.xml"};

// Mỗi <ItemData> thành ItemDef (ItemDef.cs: ItemData). Thuộc tính thiếu lấy mặc định của XmlSerializer (số 0,
// BuffID/ScriptID -1 rồi đổi thành 0); Stack thiếu giữ 1 của contract. ItemID trùng là lỗi (ToDictionary).
ItemCatalog load_items(Source& source, Data& data) {
    ItemCatalog catalog;
    for (const char* name : item_files) {
        const std::string file = std::string("Config/KT_Item/") + name;
        if (!source.exists(file)) continue;
        each(source.document(file), "ItemData", [&](const Element& e) {
            ItemDef d;
            d.id = number(e, "ItemID");
            d.name = text(e, "Name");
            d.genre = number_or(e, "Genre", 0);
            d.detail = number_or(e, "DetailType", 0);
            d.category = number_or(e, "Category", 0);
            d.particular = number_or(e, "ParticularType", 0);
            d.level = number_or(e, "Level", 0);
            d.stack = number_or(e, "Stack", 1);
            d.price = number_or(e, "Price", 0);
            d.value = number64_or(e, "ItemValue", 0);
            d.series = number_or(e, "Series", 0);
            d.bind_type = number_or(e, "BindType", 0);
            d.req_level = number_or(e, "ReqLevel", 0);
            d.buff = std::max(number_or(e, "BuffID", -1), 0);
            d.consumed = boolean_or(e, "DeductOnUse", false);
            d.script = std::max(number_or(e, "ScriptID", -1), 0);
            d.artifact = boolean_or(e, "IsArtifact", false);
            std::vector<contracts::ItemMagic> green, hidden;
            std::vector<std::pair<int, contracts::ItemBasicProp>> basic;   // (Index, thuộc tính): server OrderBy(Index)
            for (const auto& c : e.children) {
                if (c.name == "ListReqProp") d.requirements.push_back({number_or(c, "ReqPropType", 0), number_or(c, "ReqPropValue", 0)});
                else if (c.name == "ListBasicProp") {
                    contracts::ItemBasicProp p;
                    p.name = text(c, "BasicPropType");
                    for (int k = 0; k < 3; ++k) {
                        const std::string pa = "BasicPropPA" + std::to_string(k + 1);
                        p.min[std::size_t(k)] = number_or(c, (pa + "Min").c_str(), -1);
                        p.max[std::size_t(k)] = number_or(c, (pa + "Max").c_str(), -1);
                    }
                    basic.emplace_back(number_or(c, "Index", 0), std::move(p));
                }
                else if (c.name == "ListExtPram") catalog.ext[d.id].emplace(number_or(c, "Index", 0), number_or(c, "Pram", 0));   // trùng Index: lấy cái đầu
                else if (c.name == "RiderProp") {
                    if (text(c, "RidePropType") == "fastwalkrun_p") d.ride_speed = std::max(number_or(c, "RidePropPA1Min", 0), 0);
                }
                else if (c.name == "MedicineProp")
                    d.effects.push_back({text(c, "MagicName"), number_or(c, "Value", 0), number64_or(c, "Time", 0) * 1000 / 18});
                else if (c.name == "GreenProp") green.push_back({text(c, "MagicName"), number_or(c, "MagicLevel", 0)});
                else if (c.name == "HiddenProp") hidden.push_back({text(c, "MagicName"), number_or(c, "MagicLevel", 0)});
            }
            d.magic = std::move(green);
            d.magic.insert(d.magic.end(), hidden.begin(), hidden.end());
            std::stable_sort(basic.begin(), basic.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (auto& [index, p] : basic) d.basic.push_back(std::move(p));
            const int id = d.id;
            if (!data.item_defs.emplace(id, std::move(d)).second) fail("trùng ItemID " + std::to_string(id) + " (" + file + ")");
            catalog.order.push_back(id);
        });
    }
    return catalog;
}

// MoneyType của ShopTab (Entities/Enumeration.cs: MoneyType).
std::string currency(int money_type) {
    switch (money_type) {
    case 0: return "bound_silver";
    case 1: return "silver";
    case 2: return "coin";
    case 3: return "bound_coin";
    case 4: return "guild_money";
    case 5: return "store_money";
    default: return "money_type_" + std::to_string(money_type);
    }
}

// Món bán: dịch vụ shop mở bằng NPC x ShopTab.xml x ShopItem.xml x ItemDef (ShopManager.BuyItem, ShopManager.cs:216-330).
// Server lấy ShopTab và ShopItem đầu tiên trùng mã (FirstOrDefault); vật phẩm không có trong danh mục thì không bán được.
void load_shops(Source& source, Data& data) {
    const std::string tabs_file = "Config/KT_Shop/ShopTab.xml";
    const std::string items_file = "Config/KT_Shop/ShopItem.xml";
    if (!source.exists(tabs_file) || !source.exists(items_file)) return;
    struct Goods {
        int item = 0, bind = 0, goods_index = -1, goods_price = -1, limit_kind = -1, limit = -1;
        int repute = -1, repute_level = -1;
        bool other_limits = false;
    };
    std::map<int, Goods> goods;
    each(source.document(items_file), "ShopItem", [&](const Element& e) {
        Goods g;
        g.item = number_or(e, "ItemID", 0);
        g.bind = number_or(e, "Bind", 0);
        g.goods_index = number_or(e, "GoodsIndex", -1);
        g.goods_price = number_or(e, "GoodsPrice", -1);
        g.limit_kind = number_or(e, "LimitType", -1);
        g.limit = number_or(e, "LimitValue", -1);
        // Contract do-danh-vong: danh vọng tách riêng (ShopManager.cs:342-349); điều kiện còn lại bot chưa mô hình hóa.
        g.repute = number_or(e, "ReputeDBID", -1);
        g.repute_level = number_or(e, "ReputeLevel", -1);
        g.other_limits = number_or(e, "OfficialLevel", -1) != -1 || number_or(e, "Honor", -1) != -1 ||
                         number_or(e, "TongFund", -1) != -1;
        goods.try_emplace(number(e, "ID"), g);
    });
    struct Tab { int money = 0, discount = 0; bool timed = false; std::vector<int> offers; };
    std::map<int, Tab> tabs;
    each(source.document(tabs_file), "ShopTab", [&](const Element& e) {
        Tab t;
        t.money = number_or(e, "MoneyType", 0);
        t.discount = number_or(e, "Discount", 0);
        t.timed = !text(e, "TimeSaleStart").empty() || !text(e, "TimeSaleEnd").empty();
        for (const auto& c : e.children) {
            if (c.name != "ShopItem") continue;
            const auto id = as_int(c.text);
            if (!id) fail(tabs_file + ": <ShopItem> sai số");
            t.offers.push_back(*id);
        }
        tabs.try_emplace(number(e, "ShopID"), std::move(t));
    });

    // Chỉ dịch vụ mở bằng NPC: món bán gắn với nơi đặt NPC (ShopOffer::map, npc). Cùng NPC và ShopTab mà nhiều đường
    // hội thoại thì giữ đường đọc trước (ngắn nhất, analyze đi theo chiều rộng).
    std::set<std::tuple<int, int, int, int>> seen;
    for (const auto& svc : data.service_list) {
        if (svc.kind != NpcServiceKind::shop || svc.npc == 0) continue;
        const auto tab = tabs.find(svc.shop);
        if (tab == tabs.end()) continue;
        for (const int id : tab->second.offers) {
            const auto g = goods.find(id);
            if (g == goods.end()) continue;
            const auto* def = data.item(g->second.item);
            if (!def || !seen.emplace(svc.map, svc.npc, svc.shop, id).second) continue;
            ShopOffer o;
            o.map = svc.map;
            o.npc = svc.npc;
            o.shop = svc.shop;
            o.tab = svc.shop;
            o.offer = id;
            o.item = g->second.item;
            // ShopManager.cs:270-290: shop đồng, đồng khóa tính GoodsPrice; loại khác tính Price của vật phẩm.
            const int money = tab->second.money;
            o.price = money == 2 || money == 3 ? g->second.goods_price : def->price;
            o.currency = currency(money);
            o.selections = svc.selections;
            o.discount = tab->second.discount;
            o.bind = g->second.bind;
            if (g->second.goods_index != -1) {
                o.barter_item = g->second.goods_index;
                o.barter_count = g->second.goods_price;
            }
            o.limit_kind = g->second.limit_kind;
            o.limit = g->second.limit;
            o.repute = g->second.repute;
            o.repute_level = o.repute == -1 ? -1 : g->second.repute_level;
            o.faction = svc.faction;
            o.other_limits = g->second.other_limits || tab->second.timed;
            o.restricted = o.other_limits || o.repute != -1 || o.faction != 0;
            data.offer_map[o.item].push_back(std::move(o));
        }
    }
    for (auto& [item, list] : data.offer_map)
        std::sort(list.begin(), list.end(), [](const ShopOffer& a, const ShopOffer& b) {
            return std::tie(a.map, a.npc, a.shop, a.offer) < std::tie(b.map, b.npc, b.shop, b.offer);
        });
}

// Tên KE_ITEM_EQUIP_DETAILTYPE (KiemThe/Entities/Enumeration.cs:281-370) ra DetailType, như XmlSerializer đọc enum
// EquipType của Equip_Type_Rate. Đây là bảng enum của code server, không phải dữ liệu game duyệt tay.
int equip_detail(const std::string& name) {
    static const std::map<std::string, int, std::less<>> names{
        {"equip_meleeweapon", 1}, {"equip_rangeweapon", 2}, {"equip_armor", 3}, {"equip_ring", 4}, {"equip_necklace", 5},
        {"equip_amulet", 6}, {"equip_boots", 7}, {"equip_belt", 8}, {"equip_helm", 9}, {"equip_cuff", 10},
        {"equip_pendant", 11}, {"equip_horse", 12}, {"equip_mask", 13}, {"equip_book", 14}, {"equip_zhen", 15},
        {"equip_signet", 16}, {"equip_mantle", 17}, {"equip_chop", 18}, {"equip_detailnum", 18}};
    const auto it = names.find(name);
    if (it == names.end()) fail("ItemValueCaculation.xml: EquipType không có trong KE_ITEM_EQUIP_DETAILTYPE: " + name);
    return it->second;
}

// Bảng giá trị trang bị: ItemValueCaculation.xml (ItemValueObject.cs) và MagicAttribLevel.xml. Mục trùng khóa: giữ mục
// đầu, như server tra bằng FirstOrDefault.
void load_values(Source& source, Data& data) {
    auto& t = data.value_table;
    const std::string calc = "Config/KT_Item/ItemValueCaculation.xml";
    if (source.exists(calc)) {
        const auto root = source.document(calc);
        for (const auto& e : root.children) {
            if (e.name == "List_Equip_Type_Rate") t.type_rate.try_emplace(equip_detail(text(e, "EquipType")), number(e, "Value"));
            else if (e.name == "List_Equip_Level") t.level_rate.try_emplace(number(e, "Level"), number(e, "Value"));
            else if (e.name == "List_Enhance_Value") t.enhance_value.try_emplace(number(e, "EnhanceTimes"), number64_or(e, "Value", 0));
            else if (e.name == "List_Equip_Random_Pos") t.magic_position_rate.try_emplace(number(e, "MAGIC_POS"), number(e, "Value"));
            else if (e.name == "Magic_Combine_Def") {
                for (const auto& c : e.children) {
                    if (c.name == "MagicSourceDef") t.combine_source.try_emplace(text(c, "MagicName"), number(c, "Index"));
                    if (c.name != "MagicDescDef") continue;
                    // ListValue là List<int> ghi cách nhau bằng khoảng trắng.
                    std::vector<double> values;
                    std::string list = text(c, "ListValue");
                    std::replace_if(list.begin(), list.end(), [](unsigned char ch) { return ch == '\t' || ch == '\r' || ch == '\n'; }, ' ');
                    for (const auto part : split(list, ' ')) {
                        if (part.empty()) continue;
                        const auto v = as_int(part);
                        if (!v) fail(calc + ": ListValue sai số");
                        values.push_back(*v);
                    }
                    t.combine_target.try_emplace(text(c, "MagicName"), std::move(values));
                }
            }
        }
    }
    const std::string levels = "Config/KT_Item/MagicAttribLevel.xml";
    if (source.exists(levels))
        each(source.document(levels), "MagicAttribLevel", [&](const Element& e) {
            t.magic_value.try_emplace(std::pair{text(e, "MagicName"), number(e, "Level")}, number64_or(e, "ItemValue", 0));
        });
}

// Kỹ năng sống và công thức: LifeSkill.xml (ItemCraftingDef.cs: LifeSkillData.Parse, Recipe.Parse). Theo ID tăng dần;
// ID công thức trùng thì giữ công thức đầu (server tra FirstOrDefault).
void load_crafting(Source& source, Data& data) {
    const std::string file = "Config/KT_Item/LifeSkill.xml";
    if (!source.exists(file)) return;
    const auto root = source.document(file);
    std::map<int, LifeSkillDef> skills;
    std::map<int, RecipeDef> recipes;
    for (const auto& e : root.children) {
        if (e.name == "TotalSkill") {
            LifeSkillDef d;
            d.id = number(e, "Belong");
            d.name = text(e, "Name");
            d.gene = number(e, "Gene");
            d.max_level = number(e, "MaxLevel");
            skills.try_emplace(d.id, std::move(d));
        } else if (e.name == "TotalRecipe") {
            RecipeDef r;
            r.id = number(e, "ID");
            r.name = text(e, "Name");
            r.skill = number(e, "Belong");
            r.skill_level = number(e, "SkillLevel");
            r.cost = number(e, "Cost");
            r.exp = number(e, "ExpGain");
            r.make_ms = static_cast<std::int64_t>(number(e, "MakeTime")) * 1000 / 18;
            for (const auto& c : e.children) {
                if (c.name == "ListStuffRequest") r.materials.push_back({number(c, "ItemTemplateID"), number(c, "Number")});
                else if (c.name == "ListProduceOut")
                    r.products.push_back({number(c, "ItemTemplateID"), number(c, "Rate"), number(c, "Bind")});
            }
            recipes.try_emplace(r.id, std::move(r));
        }
    }
    for (auto& [id, d] : skills) data.life_skill_list.push_back(std::move(d));
    for (auto& [id, r] : recipes) data.recipe_list.push_back(std::move(r));
}

// Điểm hồi sinh mặc định: mọi thẻ con của NewbieVillages.xml (KTGlobal.cs:2179-2190, NewbieVillage.Parse); dòng bị
// comment không phải thẻ.
void load_revives(Source& source, Data& data) {
    const std::string file = "Config/KT_Setting/NewbieVillages.xml";
    if (!source.exists(file)) return;
    for (const auto& e : source.document(file).children)
        if (e.name == "Village") data.revive_list.push_back({number(e, "ID"), {number(e, "PosX"), number(e, "PosY")}});
}

// Bình Tinh Anh, Thủ Lĩnh rơi (KiemTheMobile#330, EliteEnergyDrop.cs:Parse). Thiếu file hoặc file sai thì server ghi log và không rơi gì,
// nên ở đây cũng là bảng rỗng chứ không phải lỗi nạp. Đọc sau load_items.
void load_energy_drop(Source& source, Data& data) {
    const std::string file = "Config/KT_Drop/EliteEnergyDrop.xml";
    if (!source.exists(file)) return;
    try {
        const auto root = source.document(file);
        const auto read = [](const Element& e, std::string_view key, int max) {
            const int value = number(e, key);
            if (value < 0 || value > max) fail(std::string(key) + " = " + std::to_string(value) + " không hợp lệ");
            return value;
        };
        contracts::EnergyDrop out;
        out.elite_rate = read(root, "EliteRate", 10000);
        out.leader_rate = read(root, "LeaderRate", 10000);
        out.daily_limit = read(root, "DailyLimit", std::numeric_limits<int>::max());
        for (const auto& e : root.children) {
            if (e.name != "Level") continue;
            contracts::EnergyDropTier tier{read(e, "Min", std::numeric_limits<int>::max()), {}};
            const auto items = text(e, "ItemIDs");
            for (const auto part : split(items, ';')) {
                const auto id = as_int(part);
                if (!id || !data.item_defs.contains(*id)) fail("không có vật phẩm " + std::string(part));
                tier.items.push_back(*id);
            }
            if (tier.items.empty() || items.back() == ';') fail("sai ItemIDs");
            out.tiers.push_back(std::move(tier));
        }
        std::sort(out.tiers.begin(), out.tiers.end(), [](const auto& a, const auto& b) { return a.min_level < b.min_level; });
        const auto same = [](const auto& a, const auto& b) { return a.min_level == b.min_level; };
        if (out.tiers.empty() || std::adjacent_find(out.tiers.begin(), out.tiers.end(), same) != out.tiers.end()) fail("mốc cấp bị thiếu hoặc trùng");
        data.energy = std::move(out);
    } catch (const std::exception& e) {
        std::cerr << "gamedata=WARN file=" << file << " reason=" << e.what() << "; coi như server không rơi bình\n";
    }
}

struct MapEntry { int level = 0; std::string code; std::string type; };

std::shared_ptr<const contracts::GameData> load(const fs::path& config_root) {
    Source source(config_root);
    auto data = std::make_shared<Data>();

    const auto map_config = source.document("Config/KT_Map/MapConfig.xml");
    load_quests(source.document("Config/KT_Task/SystemTasks.xml"), *data);
    data->chain = main_chain(data->quests);
    const auto catalog = load_monsters(source.document("Config/KT_Monster/Monsters.xml"));
    for (const auto& [id, def] : catalog) data->seeks[id] = def.seek;
    const auto skills = source.document("Config/KT_Skill/SkillData.xml");
    const auto properties = source.document("Config/KT_Skill/SkillPropertiesLua.xml");
    data->attack = load_attack(skills, properties);

    // Sắp theo ID để thứ tự đọc (và SHA) cố định.
    std::map<int, MapEntry> entries;
    each(map_config, "Map", [&](const Element& e) {
        const int id = number(e, "ID");
        const auto code = text(e, "MapCode");
        if (code.empty() || code == "." || code == ".." || code.find_first_of("/\\") != std::string::npos)
            fail("MapCode không hợp lệ ở map " + std::to_string(id));
        if (!entries.emplace(id, MapEntry{number(e, "MapLevel"), code, text(e, "MapType")}).second) fail("trùng ID map");
        if (entries.size() > max_maps) fail("quá nhiều map");
    });
    std::vector<NpcScript> npc_scripts;
    for (const auto& [id, entry] : entries) load_map(source, id, entry.level, entry.code, entry.type, catalog, *data, npc_scripts);
    if (data->maps.empty()) fail("không nạp được map nào");
    load_skills(skills, properties, *data);
    load_factions(source, *data);
    const auto item_catalog = load_items(source, *data);
    load_xoyo(source, *data);
    load_mi_jing(source, *data);
    load_dojo(source, *data);
    load_family_fuben(source, *data);
    load_military_camp(source, *data);
    load_bai_hu_tang(source, *data);
    load_you_long(source, *data);
    load_song_jin(source, *data);
    load_faction_battle(source, *data);
    load_guild_war(source, *data);
    load_lantern(source, *data);
    load_emperor_tomb(source, *data);
    load_firm(source, *data);
    load_services(source, std::move(npc_scripts), item_catalog, *data);
    load_firm_sources(source, *data);   // sau load_services: rương nhận ra từ script của món
    if (data->guild_war_def && data->guild_war_def->clerks.empty()) {
        std::cerr << "gamedata=WARN không đọc được Quan Lãnh Thổ; coi như server không có Tranh đoạt lãnh thổ\n";
        data->guild_war_def.reset();
    }
    if (data->bai_hu_def && data->bai_hu_def->doors.empty()) data->bai_hu_def.reset();
    if (data->emperor_tomb_def && data->emperor_tomb_def->doors.empty()) data->emperor_tomb_def.reset();
    if (data->family_fuben_def && !data->family_fuben_def->gate_map) data->family_fuben_def.reset();
    if (data->military_camp_def && !data->military_camp_def->gate_map) data->military_camp_def.reset();
    load_shops(source, *data);
    load_values(source, *data);
    load_crafting(source, *data);
    load_revives(source, *data);
    load_energy_drop(source, *data);

    data->sha = source.hex();
    return data;
}

} // namespace

std::shared_ptr<const contracts::GameData> load_game_data(const fs::path& config_root, std::string& error) {
    error.clear();
    try {
        return load(config_root);
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

} // namespace ktmbot::gamedata
