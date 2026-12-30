#include "script/lua_frontend.hpp"

#include "agent/json_text.hpp"
#include "asset/lua_script.hpp"
#include "core/embedded.hpp"
#include "script/op_batch.hpp"
#include "uidoc/op_catalog.hpp"

#include <algorithm>
#include <unordered_map>

namespace mason::editor::script {

namespace {

constexpr std::size_t kMemory = 256u * 1024 * 1024;
constexpr std::size_t kMostOutput = 4096;

// What a Lua table cannot say comes as a word (om.lua). And its fields come in any order: sorted, a script does the same every time.
Value unwired(const Value& v) {
    if (const std::string* const s = v.string()) return *s == std::string_view("\0null", 5) ? Value() : *s == std::string_view("\0list", 5) ? Value(Array{}) : v;
    if (const Array* const a = v.array()) {
        Array out;
        for (const Value& e : *a) out.push_back(unwired(e));
        return out;
    }
    if (const Object* const o = v.object()) {
        Object out;
        for (const auto& [name, value] : *o) out.emplace_back(name, unwired(value));
        std::ranges::sort(out, {}, &Field::first);
        return out;
    }
    return v;
}

bool empty_table(const Value& v) { return v.object() && v.object()->empty(); }

class Host {
public:
    explicit Host(Commands& on) : on_(on) {}

    Value answer(std::string_view name, const std::vector<Value>& arguments) {
        try {
            return Object{{"value", call(name, unwired(arguments.empty() ? Value(Object{}) : arguments.front()))}};
        } catch (const CommandError& e) {
            return Object{{"error", e.what()}, {"hint", e.hint.empty() ? Value() : Value(e.hint)}};
        } catch (const std::exception& e) {
            return Object{{"error", std::string("Command failed: ") + e.what()}};
        }
    }
    std::string output() const { return cut_ ? printed_ + "\n…(output truncated)" : printed_; }

private:
    using Question = Value (Host::*)(const Value& about);

    Value call(std::string_view name, Value about) {
        static const std::unordered_map<std::string_view, Question> questions{
            {"print", &Host::print}, {"json", &Host::json}, {"info", &Host::info}, {"part_names", &Host::part_names}, {"facing", &Host::facing}, {"vertex", &Host::vertex},
            {"subdivide_edge", &Host::subdivide_edge}, {"mirror_part", &Host::mirror_part}, {"summary", &Host::summary}, {"anim_info", &Host::anim_info}, {"texture_info", &Host::texture_info},
            {"texture_region", &Host::texture_region}, {"texture_noise", &Host::texture_noise}, {"canvas_noise", &Host::canvas_noise}, {"canvas_paint_grid", &Host::canvas_paint_grid}, {"canvas_info", &Host::canvas_info},
            {"canvas_layers", &Host::canvas_layers}, {"canvas_region", &Host::canvas_region}, {"canvas_describe", &Host::canvas_describe}, {"ui_queue", &Host::ui_queue},
            {"ui_use", &Host::ui_use}, {"ui_label", &Host::ui_label}, {"ui_pending", &Host::ui_pending}, {"ui_read", &Host::ui_read}};
        if (const auto at = questions.find(name); at != questions.end()) return (this->*at->second)(about);
        const Op* const op = find_op(name);
        if (!op) throw std::invalid_argument("there is no command '" + std::string(name) + "'");
        for (auto& [field, value] : *about.object()) {
            if (empty_table(value) && field != "legend") value = Array{};
        }
        if (name == "create_part" || name == "duplicate_part" || name == "rename_part") {
            if (const Text called = text(about, "name"); !called || blank(*called)) throw CommandError("part name is required");
        }
        try {
            op->check(about);
        } catch (const std::invalid_argument& e) {
            throw CommandError(e.what());
        }
        const auto made = op->run(on_, about, {});
        return made ? numbers(*made) : Value();
    }

    static Text text(const Value& about, std::string_view key) { return about[key].string() ? Text(*about[key].string()) : std::nullopt; }
    static int whole(const Value& v, std::string_view key) {
        if (!v.is_number()) throw CommandError("\"" + std::string(key) + "\" must be a number");
        return static_cast<int>(v.as_number(0));
    }
    static std::optional<Ints> ints(const Value& v, std::string_view key) {
        if (v.is_null()) return std::nullopt;
        if (!v.array()) throw CommandError("\"" + std::string(key) + "\" must be a list of numbers");
        Ints out;
        for (const Value& n : *v.array()) out.push_back(whole(n, key));
        return out;
    }
    static paint::Box box(const Value& about) {
        const auto r = ints(about["rect"], "rect");
        if (!r || r->size() != 4) throw CommandError("rect must be [x,y,w,h]");
        return {(*r)[0], (*r)[1], (*r)[2], (*r)[3]};
    }

    // ---- The model
    Value info(const Value& about) { return on_.model.info(text(about, "part")).value(); }
    Value part_names(const Value&) {
        const auto names = on_.model.names();
        return Array(names.begin(), names.end());
    }
    Value facing(const Value& about) { return numbers(on_.model.facing(text(about, "part"), text(about, "direction"))); }
    Value vertex(const Value& about) {
        const Vec3 v = on_.model.vertex(text(about, "part"), whole(about["index"], "index"));
        return numbers(std::span<const float>(v));
    }
    Value subdivide_edge(const Value& about) {  // as an op it says nothing
        return on_.model.subdivide(text(about, "part"), whole(about["v_a"], "v_a"), whole(about["v_b"], "v_b"), static_cast<float>(about["t"].as_number(0)));
    }
    Value mirror_part(const Value& about) {  // nor does this one say what the new part is called
        const std::string axis = about["axis"].as_string();
        return on_.model.mirror(text(about, "part"), axis.empty() ? '?' : axis[0], text(about, "name")).name;
    }
    Value summary(const Value&) { return on_.model.summary(); }
    Value anim_info(const Value& about) { return on_.anim.info(text(about, "clip")); }

    // ---- Pixels
    static NoiseWish noise(const Value& about) {
        find_op("canvas_noise")->check(about);
        NoiseWish w = noise_of(about);
        const double seed = about["seed"].as_number(0);  // all of it: only in ops it is a float
        w.seed = static_cast<std::int64_t>(std::clamp(seed, -9.2233720368547748e18, 9.2233720368547748e18));
        return w;
    }
    Value texture_noise(const Value& about) { return on_.textures.noise(text(about, "part"), whole(about["face"], "face"), noise(about)), Value(); }
    Value texture_info(const Value& about) { return on_.textures.info(text(about, "part"), whole(about["face"], "face")); }
    Value texture_region(const Value& about) { return on_.textures.region(text(about, "part"), whole(about["face"], "face"), box(about)); }
    Value canvas_noise(const Value& about) { return on_.canvas.noise(noise(about)), Value(); }
    Value canvas_paint_grid(const Value& about) {  // blank rows count here: an op has always left them out
        std::vector<std::string> rows;
        if (!about["rows"].array() && !empty_table(about["rows"])) throw CommandError("rows must be a list of strings");
        if (const Array* const all = about["rows"].array()) {
            for (const Value& r : *all) rows.push_back(r.as_string());
        }
        std::vector<std::pair<std::string, std::string>> legend;
        for (const auto& [glyph, color] : *about["legend"].object()) legend.emplace_back(glyph, color.as_string());
        on_.canvas.paint_grid(rows, legend, {whole(about["x"], "x"), whole(about["y"], "y")}, about["clear_dots"].as_bool(false));
        return {};
    }
    Value canvas_info(const Value&) { return on_.canvas.info(); }
    Value canvas_layers(const Value&) { return on_.canvas.layers(); }
    Value canvas_region(const Value& about) { return on_.canvas.region(box(about)); }
    Value canvas_describe(const Value& about) {
        return on_.canvas.describe(about["layer"].is_null() ? std::nullopt : Whole(whole(about["layer"], "layer")), ints(about["rect"], "rect"),
                                   whole(about["tolerance"], "tolerance"), whole(about["max_colors"], "max_colors"), about["rle"].as_bool(false), about["hex"].as_bool(false));
    }

    // ---- UI documents
    Value ui_queue(const Value& about) {
        Value op = about["op"];
        const uidoc::Op* const known = uidoc::find_op(op["op"].as_string());
        if (known && op.object()) {
            for (auto& [field, value] : *op.object()) {  // {} is an object or a list, whichever fits
                const auto shape = known->shape(field);
                if (shape && empty_table(value) && !accepts(*shape, value)) value = Array{};
            }
        }
        on_.ui.queue(op);
        return {};
    }
    Value ui_use(const Value& about) { return on_.ui.use(text(about, "document")), Value(); }
    Value ui_label(const Value& about) { return on_.ui.label(text(about, "text")), Value(); }
    Value ui_pending(const Value&) { return on_.ui.batch(); }
    Value ui_read(const Value& about) { return on_.ui.read(about["what"].as_string(), text(about, "key"), about["flag"].as_bool(false)); }

    // ---- Words
    Value json(const Value& about) { return agent::compact_json(about["value"]); }
    Value print(const Value& about) {
        const std::string said = about["text"].as_string();
        std::size_t room = std::min(said.size(), kMostOutput - printed_.size());
        cut_ = cut_ || room < said.size();
        while (room > 0 && room < said.size() && (static_cast<unsigned char>(said[room]) & 0xC0) == 0x80) --room;  // no half letters
        printed_.append(said, 0, room);
        return {};
    }

    Commands& on_;
    std::string printed_;
    bool cut_ = false;
};

bool in_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

}  // namespace

std::string run_lua(Commands& on, const std::string& source, std::chrono::milliseconds longest) {
    static const std::string_view module = embedded_file("/script/om.lua").value();
    Host host(on);
    try {
        LuaScript lua(module, [&](std::string_view name, const std::vector<Value>& arguments) { return host.answer(name, arguments); }, kMemory, longest);
        const std::vector<Value> out = lua.call(lua.reference("__run"), {Value(source)});
        const Value end = out.empty() ? Value() : out.front();
        if (end["error"].is_null()) return host.output();
        throw ScriptError(end["error"].as_string(), end["hint"].as_string(), end["line"].is_number() ? Whole(static_cast<int>(end["line"].as_number(0))) : std::nullopt);
    } catch (const LuaTooLong&) {
        throw ScriptError("Script timed out after " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(longest).count()) + "s and was stopped",
                          "avoid unbounded loops; raise timeout_sec for long builds", std::nullopt);
    }
}

bool only_edits_ui(std::string_view source) {
    constexpr std::string_view harmless[] = {"ui", "null", "list", "help", "HELP", "math", "OmError"};
    bool any = false;
    for (std::size_t at = 0; (at = source.find("om", at)) != std::string_view::npos; at += 2) {
        const char before = at > 0 ? source[at - 1] : ' ', after = at + 2 < source.size() ? source[at + 2] : ' ';
        if (in_word(before) || in_word(after) || before == '.' || before == '"' || before == '\'') continue;
        std::size_t next = source.find_first_not_of(" \t", at + 2);
        if (next != std::string_view::npos && source[next] == '=') continue;  // local om = require("om")
        if (next == std::string_view::npos || source[next] != '.') return false;  // the module itself is given away
        const std::size_t from = next + 1;
        std::size_t to = from;
        while (to < source.size() && in_word(source[to])) ++to;
        const std::string_view name = source.substr(from, to - from);
        if (!std::ranges::contains(harmless, name)) return false;
        any = any || name == "ui";
    }
    return any;
}

}  // namespace mason::editor::script
