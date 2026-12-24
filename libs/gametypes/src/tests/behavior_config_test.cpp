// Tiêu chí xong của contract config-hanh-vi cho libs/gametypes (config/README.md, mục "Tiêu chí xong").
// Bật bằng -DKTMBOT_BEHAVIOR_CRITERIA=ON; PR cài đặt bỏ cờ để test chạy ở mọi lần build.
// Đối số 1: thư mục config/ của repo (behavior.schema.json, behavior.default.json).
#include "../contract/behavior_config.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

using namespace ktmbot::contracts;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void expect(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cerr << "FAIL " << what << "\n"; }
}
bool has_problem(const std::vector<BehaviorProblem>& p, const std::string& origin, const std::string& key) {
    for (const auto& x : p) if (x.origin == origin && x.key == key && !x.reason.empty()) return true;
    return false;
}
std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s; s << in.rdbuf(); return s.str();
}
void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// Schema nhỏ đủ mọi kiểu. Không có giá trị mặc định nào.
const std::string kSchema = R"({
  "x-version": 1, "type": "object", "additionalProperties": false,
  "x-groups": [{"id": "a", "label": "Nhóm A"}, {"id": "k", "label": "Kỹ thuật"}],
  "x-checks": [{"left": "probe", "op": ">", "right": "tol", "factor": 2, "message": "probe phải lớn hơn hai lần tol"},
               {"left": ["n", "tol"], "op": ">", "value": 100, "when": {"key": "money", "equals": "bound_then_silver"},
                "message": "n + tol phải lớn hơn 100 khi trả bằng bạc thường"}],
  "properties": {
    "on":    {"type": "boolean", "x-group": "a", "x-kind": "behavior", "x-label": "Bật", "description": "Công tắc."},
    "n":     {"type": "integer", "x-group": "a", "x-kind": "behavior", "x-label": "Số", "description": "Số nguyên.",
              "minimum": 0, "maximum": 50},
    "money": {"type": "string", "x-group": "a", "x-kind": "behavior", "x-label": "Tiền", "description": "Lựa chọn.",
              "enum": ["bound", "bound_then_silver"]},
    "order": {"type": "array", "x-group": "a", "x-kind": "behavior", "x-label": "Thứ tự", "description": "Danh sách.",
              "x-ordered": true, "items": {"type": "string", "enum": ["x", "y", "z"]}, "uniqueItems": true,
              "minItems": 1, "maxItems": 3},
    "maps":  {"type": "array", "x-group": "a", "x-kind": "behavior", "x-label": "Map", "description": "Theo mẫu.",
              "items": {"type": "string", "pattern": "^[a-z0-9_]{1,40}$"}, "uniqueItems": true,
              "minItems": 0, "maxItems": 8},
    "probe": {"type": "number", "x-group": "a", "x-kind": "behavior", "x-label": "Dò", "description": "Số thực.",
              "minimum": 1, "maximum": 1000},
    "tol":   {"type": "integer", "x-group": "k", "x-kind": "technical", "x-label": "Sai số", "description": "Kỹ thuật.",
              "minimum": 1, "maximum": 1000}
  }
})";
const std::string kDefault =
    R"({"on": true, "n": 2, "money": "bound", "order": ["x", "y", "z"], "maps": ["village", "city"], "probe": 200, "tol": 40})";

void schema_rules() {
    BehaviorSchema s; std::string error;
    expect(parse_behavior_schema(kSchema, s, error), "schema hợp lệ được nạp: " + error);
    expect(s.version == kBehaviorSchemaVersion && s.keys.size() == 7 && s.groups.size() == 2, "đủ khóa, nhóm, phiên bản");
    expect(s.sha.size() == 64, "schema có SHA-256");
    expect(s.keys[0].key == "on" && s.keys[6].key == "tol", "giữ thứ tự khóa của file");
    const auto* tol = s.find("tol");
    expect(tol && tol->kind == BehaviorKind::technical && tol->minimum == 1 && tol->maximum == 1000, "đọc khoảng, loại");
    const auto* order = s.find("order");
    expect(order && order->type == BehaviorType::list && order->ordered && order->options.size() == 3, "list có enum");
    expect(s.find("khong_co") == nullptr, "find khóa lạ trả nullptr");
    expect(s.checks.size() == 2 && s.checks[0].factor == 2 && s.checks[0].left == std::vector<std::string>{"probe"},
           "đọc x-checks một khóa");
    expect(s.checks[1].left.size() == 2 && s.checks[1].right.empty() && s.checks[1].value == 100 &&
               s.checks[1].when_key == "money" && s.checks[1].when_equals == "bound_then_silver",
           "đọc x-checks tổng nhiều khóa có điều kiện");

    auto rejects = [](std::string text, const std::string& what) {
        BehaviorSchema s; std::string error;
        expect(!parse_behavior_schema(text, s, error) && !error.empty(), "schema bị từ chối: " + what);
    };
    auto swap = [](std::string text, const std::string& from, const std::string& to) {
        text.replace(text.find(from), from.size(), to); return text;
    };
    rejects(swap(kSchema, R"("minimum": 0, "maximum": 50)", R"("minimum": 0, "maximum": 50, "default": 2)"),
            "có từ khóa default");
    rejects(swap(kSchema, R"("x-version": 1)", R"("x-version": 999)"), "x-version khác code");
    rejects(swap(kSchema, R"("x-label": "Bật", )", ""), "thiếu x-label");
    rejects(swap(kSchema, R"("description": "Công tắc.")", R"("x-note": "")"), "thiếu description");
    rejects(swap(kSchema, R"("x-group": "a", "x-kind": "behavior", "x-label": "Bật")",
                 R"("x-group": "zz", "x-kind": "behavior", "x-label": "Bật")"), "nhóm không có trong x-groups");
    rejects(swap(kSchema, R"("minimum": 0, "maximum": 50)", R"("minimum": 0)"), "integer thiếu maximum");
    rejects(swap(kSchema, R"("right": "tol")", R"("right": "money")"), "x-checks nhắc khóa không phải số");
    rejects(swap(kSchema, R"("when": {"key": "money")", R"("when": {"key": "n")"), "when nhắc khóa không phải choice");
    rejects("{", "JSON hỏng");
}

BehaviorSchema schema() {
    BehaviorSchema s; std::string error;
    if (!parse_behavior_schema(kSchema, s, error)) throw std::runtime_error(error);
    return s;
}

void merge_rules() {
    const auto s = schema();
    const BehaviorLayer d{"default", "behavior.default.json", kDefault};
    const BehaviorLayer world{"world:qa", "worlds/qa.json", R"({"n": 3, "maps": ["village"]})"};
    const BehaviorLayer bot{"bot:b1", "bots/b1.json", R"({"n": 7, "on": false})"};
    const BehaviorLayer layers[] = {d, world, bot};
    const auto r = merge_behavior(s, layers);
    expect(r.ok(), "default → world → bot hợp nhất được");
    if (r.config) {
        const auto& c = *r.config;
        expect(c.integer("n") == 7 && c.origin("n") == "bot:b1", "bot đè world đè default");
        expect(!c.flag("on") && c.origin("on") == "bot:b1", "bot đè công tắc");
        expect(c.list("maps") == std::vector<std::string>{"village"} && c.origin("maps") == "world:qa",
               "list thay cả danh sách, không nối");
        expect(c.choice("money") == "bound" && c.origin("money") == "default", "khóa không ai đè lấy default");
        expect(c.number("probe") == 200 && c.number("tol") == 40, "number đọc được cả integer");
        expect(c.sha().size() == 64 && c.json().find("\"origin\":\"bot:b1\"") != std::string::npos, "sha và json");
        bool threw = false;
        try { (void)c.integer("khong_co"); } catch (const std::logic_error&) { threw = true; }
        expect(threw, "đọc khóa không có trong schema ném logic_error");
        threw = false;
        try { (void)c.flag("n"); } catch (const std::logic_error&) { threw = true; }
        expect(threw, "đọc sai kiểu ném logic_error");
    }
    const BehaviorLayer same_values[] = {d, BehaviorLayer{"bot:b1", "bots/b1.json", R"({"n": 2})"}};
    const auto plain = merge_behavior(s, std::span(&d, 1));
    const auto overridden_same = merge_behavior(s, same_values);
    expect(plain.ok() && overridden_same.ok() && plain.config->sha() == overridden_same.config->sha(),
           "sha chỉ theo giá trị hiệu lực");

    // Lỗi: không có config, liệt kê đủ lỗi với nguồn và khóa.
    const BehaviorLayer partial{"default", "behavior.default.json", R"({"on": true})"};
    auto bad = merge_behavior(s, std::span(&partial, 1));
    expect(!bad.ok() && !bad.config && has_problem(bad.problems, "default", "n") &&
               has_problem(bad.problems, "default", "tol"), "default thiếu khóa thì không có config");
    const BehaviorLayer wrong{"bot:b1", "bots/b1.json",
                              R"({"n": 51, "on": "yes", "money": "gold", "order": ["x", "x"], "maps": ["Bad Map"], "la": 1})"};
    const BehaviorLayer with_wrong[] = {d, wrong};
    bad = merge_behavior(s, with_wrong);
    expect(!bad.config, "lớp bot sai thì không có config");
    for (const char* key : {"n", "on", "money", "order", "maps", "la"})
        expect(has_problem(bad.problems, "bot:b1", key), std::string("báo lỗi khóa ") + key);
    const BehaviorLayer broken{"bot:b1", "bots/b1.json", R"({"n": )"};
    const BehaviorLayer with_broken[] = {d, broken};
    bad = merge_behavior(s, with_broken);
    expect(!bad.config && has_problem(bad.problems, "bot:b1", ""), "JSON hỏng là lỗi cả file");
    const BehaviorLayer check{"bot:b1", "bots/b1.json", R"({"probe": 80})"};
    const BehaviorLayer with_check[] = {d, check};
    bad = merge_behavior(s, with_check);
    expect(!bad.config && (has_problem(bad.problems, "bot:b1", "probe") || has_problem(bad.problems, "bot:b1", "tol")),
           "x-checks kiểm trên bản hợp nhất");
    // Ràng buộc có điều kiện: default (money = bound) bỏ qua; bot chọn bound_then_silver thì n + tol = 42 <= 100 là lỗi.
    const BehaviorLayer when_on{"bot:b1", "bots/b1.json", R"({"money": "bound_then_silver"})"};
    const BehaviorLayer with_when[] = {d, when_on};
    bad = merge_behavior(s, with_when);
    expect(!bad.config && !bad.problems.empty(), "x-checks có when kiểm khi điều kiện đúng");
    const BehaviorLayer when_ok{"bot:b1", "bots/b1.json", R"({"money": "bound_then_silver", "tol": 99})"};
    const BehaviorLayer with_when_ok[] = {d, when_ok};
    expect(merge_behavior(s, with_when_ok).ok(), "x-checks có when đạt khi tổng đủ");
    const auto layer_only = check_behavior_layer(s, wrong, false);
    expect(has_problem(layer_only, "bot:b1", "n") && !has_problem(layer_only, "bot:b1", "tol"),
           "check_behavior_layer không đòi đủ khóa khi complete = false");
}

void patch_rules() {
    const auto s = schema();
    std::vector<BehaviorProblem> problems;
    auto next = patch_behavior_layer(s, "{}", R"({"n": 3, "on": false})", problems);
    expect(next && problems.empty(), "patch đặt khóa");
    if (next) {
        expect(next->find("\"on\"") < next->find("\"n\""), "chuẩn hóa theo thứ tự schema");
        auto removed = patch_behavior_layer(s, *next, R"({"n": null})", problems);
        expect(removed && removed->find("\"n\"") == std::string::npos && removed->find("\"on\"") != std::string::npos,
               "null xóa khóa về lớp dưới");
    }
    problems.clear();
    expect(!patch_behavior_layer(s, "{}", R"({"n": 99})", problems) && !problems.empty() && problems[0].key == "n",
           "patch ngoài khoảng bị từ chối");
    problems.clear();
    expect(!patch_behavior_layer(s, "{}", "[1]", problems) && !problems.empty(), "patch không phải object bị từ chối");
}

void files_rules(const fs::path& repo_config) {
    const fs::path dir = fs::temp_directory_path() / ("ktmbot-behavior-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    std::vector<BehaviorProblem> problems;
    expect(!open_behavior_files(dir.string(), problems) && !problems.empty(), "thiếu schema/default thì không mở");

    put(dir / "behavior.schema.json", kSchema);
    put(dir / "behavior.default.json", R"({"on": true})");
    problems.clear();
    expect(!open_behavior_files(dir.string(), problems) && has_problem(problems, "default", "n"),
           "default thiếu khóa thì không mở (không có dự phòng trong code)");

    put(dir / "behavior.default.json", kDefault);
    problems.clear();
    auto files = open_behavior_files(dir.string(), problems);
    expect(files && problems.empty(), "mở thư mục hợp lệ");
    if (!files) { fs::remove_all(dir); return; }
    BotRecord b1{"b1", "qa", "g1", "acc", "eco", "online", "offline", 0};
    auto r = files->load(b1);
    expect(r.ok() && r.config->integer("n") == 2, "bot chưa có file dùng default");
    const auto stamp0 = files->stamp(b1);

    put(dir / "groups" / "g1.json", R"({"n": 4})");
    put(dir / "bots" / "b1.json", R"({"on": false})");
    expect(files->stamp(b1) != stamp0, "stamp đổi khi có file mới");
    r = files->load(b1);
    expect(r.ok() && r.config->integer("n") == 4 && r.config->origin("n") == "group:g1" && !r.config->flag("on"),
           "đọc đủ lớp group và bot");

    // Ghi qua manager: đúng thì ghi nguyên tử, sai thì không đụng file.
    const auto before = files->read(BehaviorScope::bot, "b1");
    auto w = files->write(BehaviorScope::bot, "b1", R"({"n": 9})", "", &b1, false);
    expect(w.ok && !w.conflict && w.after_sha.size() == 64 && files->load(b1).config->integer("n") == 9, "ghi patch hợp lệ");
    auto stale = files->write(BehaviorScope::bot, "b1", R"({"n": 8})", w.before_sha, &b1, false);
    expect(!stale.ok && stale.conflict && files->load(b1).config->integer("n") == 9, "base_sha cũ thì xung đột, không ghi");
    auto invalid = files->write(BehaviorScope::bot, "b1", R"({"n": 77})", "", &b1, false);
    expect(!invalid.ok && has_problem(invalid.problems, "bot:b1", "n"), "patch sai bị từ chối");
    expect(files->read(BehaviorScope::bot, "b1") == w.json && before != w.json, "file giữ nguyên khi bị từ chối");
    auto dry = files->write(BehaviorScope::bot, "b1", R"({"n": 5})", "", &b1, true);
    expect(dry.ok && files->load(b1).config->integer("n") == 9, "dry_run không ghi");
    auto unsafe = files->write(BehaviorScope::bot, "../x", R"({"n": 5})", "", &b1, false);
    expect(!unsafe.ok && !fs::exists(dir / "x.json"), "tên file lạ bị từ chối");

    // Người sửa tay làm hỏng file: load báo lỗi đúng nguồn, không có config.
    put(dir / "bots" / "b1.json", R"({"n": "nhiều"})");
    r = files->load(b1);
    expect(!r.config && has_problem(r.problems, "bot:b1", "n"), "file bot sai thì không có config");
    fs::remove_all(dir);

    // Schema thật của repo nạp được; có behavior.default.json thì phải đủ khóa và hợp lệ.
    BehaviorSchema real; std::string error;
    expect(parse_behavior_schema(slurp(repo_config / "behavior.schema.json"), real, error),
           "config/behavior.schema.json nạp được: " + error);
    if (fs::exists(repo_config / "behavior.default.json")) {
        const BehaviorLayer d{"default", "config/behavior.default.json", slurp(repo_config / "behavior.default.json")};
        const auto merged = merge_behavior(real, std::span(&d, 1));
        expect(merged.ok(), "config/behavior.default.json đủ khóa và hợp lệ");
        for (const auto& p : merged.problems) std::cerr << "  " << p.origin << " " << p.key << ": " << p.reason << "\n";
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: behavior_config_test <repo>/config\n"; return 2; }
    try {
        schema_rules();
        merge_rules();
        patch_rules();
        files_rules(argv[1]);
    } catch (const std::exception& e) {
        std::cerr << "FAIL ngoại lệ: " << e.what() << "\n";
        return 1;
    }
    if (failures) { std::cerr << failures << " tiêu chí chưa đạt\n"; return 1; }
    std::cout << "behavior_config: PASS\n";
    return 0;
}
