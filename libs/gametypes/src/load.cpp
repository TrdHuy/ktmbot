// Đọc config server thành contracts::GameData. Mọi thứ trong config đều được nạp, không lọc theo danh sách.
#include "contract/gamedata.hpp"
#include "lua.hpp"
#include "xml.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>

namespace ktmbot::gamedata {
namespace {

namespace fs = std::filesystem;
using contracts::AttackSkill;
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
    std::optional<AttackSkill> attack;
    std::map<int, QuestDef> quests;
    std::vector<int> chain;
    std::vector<FactionDef> faction_list;
    std::map<int, SkillDef> skill_defs;
    std::vector<NpcService> service_list;

    const std::string& source_sha() const override { return sha; }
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
    const AttackSkill* basic_attack() const override { return attack ? &*attack : nullptr; }
    // Chưa nạp: config không nói NPC nào mở tab cửa hàng nào (chỉ có trong script Lua).
    std::vector<ShopOffer> offers(int) const override { return {}; }
    const QuestDef* quest(int id) const override {
        const auto it = quests.find(id);
        return it == quests.end() ? nullptr : &it->second;
    }
    std::vector<int> main_line() const override { return chain; }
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

std::optional<int> as_int(std::string_view text) {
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

struct MonsterDef { std::string name; int level = 0; bool ordinary = false; };

std::map<int, MonsterDef> load_monsters(const Element& root) {
    std::map<int, MonsterDef> out;
    each(root, "Monster", [&](const Element& e) {
        const int id = number(e, "ID");
        out[id] = {text(e, "Name"), number(e, "Level"), number(e, "MonsterType") == 0};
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
    if (data.quests.empty()) fail("không có nhiệm vụ nào");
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

void load_map(Source& source, int id, int level, const std::string& code,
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
    info.copy_scene = flag(setting.child("Base"), "IsCopyScene");
    const auto* skill = setting.child("Skill");
    info.allow_attack = flag(skill, "AllowUseSkill") && flag(skill, "AllowUseOffensiveSkill") && text(*skill, "BanSkills").empty();

    each(source.document(dir + "npcs.xml"), "NPC", [&](const Element& e) {
        const int npc = number(e, "Code");
        data.npc_spots.emplace(npc, NpcSpot{id, npc, {number(e, "X"), number(e, "Y")}});
        // ScriptID chỉ dùng cho dịch vụ (B3): sai hoặc thiếu thì coi như NPC không có script.
        if (const auto script = as_int(text(e, "ScriptID")); script && *script > 0) scripts.push_back({id, npc, *script});
    });
    each(source.document(dir + "teleports.xml"), "Teleport", [&](const Element& e) {
        data.all_gates.push_back({id, number(e, "Code"), {number(e, "X"), number(e, "Y")}, number(e, "Radius"),
                                  number(e, "To"), {number(e, "ToX"), number(e, "ToY")}});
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
        }
        spawn.areas.push_back({{number(e, "X"), number(e, "Y")}, number(e, "Radius"), count});
    });
    for (auto& [monster, spawn] : found) data.monsters[monster].push_back(std::move(spawn));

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

void load_skills(const Element& skills, Data& data) {
    each(skills, "Skill", [&](const Element& e) {
        const auto id = as_int(text(e, "ID"));
        if (!id) return;
        data.skill_defs.emplace(*id, SkillDef{*id, loose(e, "FactionID"), loose(e, "SubID"), loose(e, "RequireLevel"),
                                              loose(e, "MaxSkillLevel"), truthy(text(e, "IsPhysical")), truthy(text(e, "IsDamageSkill"))});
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

// Vật phẩm có script, đọc như Item_Manager.cs của server: mọi *.xml dưới Config/KT_Item/TotalItem, kể cả thư mục con.
std::vector<std::pair<int, int>> item_scripts(Source& source) {
    const std::string dir = "Config/KT_Item/TotalItem";
    std::vector<std::pair<int, int>> out;
    if (!source.directory(dir)) return out;
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(source.root() / dir))
        if (entry.is_regular_file() && entry.path().extension() == ".xml")
            files.push_back(fs::relative(entry.path(), source.root()).generic_string());
    std::sort(files.begin(), files.end());
    for (const auto& file : files)
        each(source.document(file), "ItemData", [&](const Element& e) {
            const auto item = as_int(text(e, "ItemID"));
            const auto script = as_int(text(e, "ScriptID"));
            if (item && script && *item > 0 && *script > 0) out.emplace_back(*item, *script);
        });
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// Dịch vụ từ LuaScripts: npcs.xml@ScriptID / TotalItem@ScriptID -> ScriptIndex.xml -> file Lua (AGENTS.md).
void load_services(Source& source, std::vector<NpcScript> npcs, Data& data) {
    if (!source.exists(lua_root + "ScriptIndex.xml")) return;
    std::map<int, std::string> index;
    each(source.document(lua_root + "ScriptIndex.xml"), "Script", [&](const Element& e) {
        const auto id = as_int(text(e, "ID"));
        if (!id || *id <= 0) return;
        if (auto file = script_file(text(e, "Dir"))) index.emplace(*id, std::move(*file));
    });
    std::map<int, int> faction_of_map;
    if (source.exists(lua_root + "ScriptGlobal.lua")) faction_of_map = lua::faction_by_map(source.read(lua_root + "ScriptGlobal.lua"));
    const auto items = item_scripts(source);
    std::sort(npcs.begin(), npcs.end());
    npcs.erase(std::unique(npcs.begin(), npcs.end()), npcs.end());

    // Đọc mỗi file Lua được trỏ tới một lần, theo thứ tự ScriptID (SHA cố định).
    std::set<int> used;
    for (const auto& n : npcs) used.insert(n.script);
    for (const auto& [item, script] : items) used.insert(script);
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
    for (const auto& [item, script] : items)
        for (const auto& a : actions(script, true)) add(a, script, 0, 0, item);
}

struct MapEntry { int level = 0; std::string code; };

std::shared_ptr<const contracts::GameData> load(const fs::path& config_root) {
    Source source(config_root);
    auto data = std::make_shared<Data>();

    const auto map_config = source.document("Config/KT_Map/MapConfig.xml");
    load_quests(source.document("Config/KT_Task/SystemTasks.xml"), *data);
    data->chain = main_chain(data->quests);
    const auto catalog = load_monsters(source.document("Config/KT_Monster/Monsters.xml"));
    const auto skills = source.document("Config/KT_Skill/SkillData.xml");
    data->attack = load_attack(skills, source.document("Config/KT_Skill/SkillPropertiesLua.xml"));

    // Sắp theo ID để thứ tự đọc (và SHA) cố định.
    std::map<int, MapEntry> entries;
    each(map_config, "Map", [&](const Element& e) {
        const int id = number(e, "ID");
        const auto code = text(e, "MapCode");
        if (code.empty() || code == "." || code == ".." || code.find_first_of("/\\") != std::string::npos)
            fail("MapCode không hợp lệ ở map " + std::to_string(id));
        if (!entries.emplace(id, MapEntry{number(e, "MapLevel"), code}).second) fail("trùng ID map");
        if (entries.size() > max_maps) fail("quá nhiều map");
    });
    std::vector<NpcScript> npc_scripts;
    for (const auto& [id, entry] : entries) load_map(source, id, entry.level, entry.code, catalog, *data, npc_scripts);
    if (data->maps.empty()) fail("không nạp được map nào");
    load_skills(skills, *data);
    load_factions(source, *data);
    load_services(source, std::move(npc_scripts), *data);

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
