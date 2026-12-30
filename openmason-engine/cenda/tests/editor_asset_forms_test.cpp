// Scripts that draw parts of a game's assets, and the game's objects they ask for (apps/editor src/asset; OpenMason #211), without a window.

#include "asset/asset_document.hpp"
#include "asset/form_values.hpp"
#include "asset/lua_script.hpp"
#include "core/log.hpp"
#include "editor_asset_small_game.hpp"

#include <cstdio>
#include <set>
#include <thread>

using namespace mason::editor;
using namespace mason::editor::asset;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

void check_same(int line, const std::string& is, const std::string& wanted) {
    if (is == wanted) return;
    std::fprintf(stderr, "%s:%d: is\n%s\nnot\n%s\n", __FILE__, line, is.c_str(), wanted.c_str());
    ++failures;
}
#define CHECK_SAME(is, wanted) check_same(__LINE__, is, wanted)

template <typename F>
std::string refusal(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "(nothing was refused)";
}

Value json(std::string_view text) {
    std::string error;
    auto v = parse_json(text, &error);
    if (!v) throw std::runtime_error(error);
    return *v;
}
std::string line(const Value& v) {  // without the spaces
    std::string out;
    bool quoted = false;
    for (const char c : write_json(v)) {
        if (c == '"') quoted = !quoted;
        if (quoted || !std::string_view(" \n\r").contains(c)) out += c;
    }
    return out;
}

// What a script draws is pressed by its label.
class Hands final : public FormUi {
public:
    std::set<std::string> press;
    std::vector<std::string> seen;
    Value call(std::string_view what, const std::vector<Value>& a) override {
        const std::string label = a.empty() ? "" : a[0].as_string();
        seen.push_back(std::string(what) + (label.empty() ? "" : " " + label));
        if (what == "checkbox") return press.contains(label) ? Value(!a[1].as_bool(false)) : Value();
        if (what.starts_with("begin_")) return true;
        if (what == "button") return press.contains(label);
        return {};
    }
};

std::size_t errors_logged() {
    std::size_t n = 0;
    for (const LogLine& l : Log::instance().lines()) n += l.level == Level::error;
    return n;
}

void a_script() {
    std::vector<std::string> calls;
    LuaScript script("local host = __host; __host = nil; function say(...) return host('say', ...) end; function twice(x) return x, x + 1 end",
                     [&](std::string_view name, const std::vector<Value>& a) -> Value {
                         calls.push_back(std::string(name) + std::to_string(a.size()));
                         if (!a.empty() && a[0].as_string() == "no") throw std::runtime_error("not that");
                         return a.empty() ? Value() : a[0];
                     },
                     4u << 20, std::chrono::milliseconds(200));
    const int twice = script.reference("twice");
    CHECK(script.call(twice, {Value(3)}) == (std::vector<Value>{Value(3), Value(4)}));
    CHECK(refusal([&] { script.run("twice(1)", "again.lua"); }).contains("twice"));  // no global any more
    CHECK(refusal([&] { script.reference("nothing"); }).contains("nothing"));
    script.run("assert(__host == nil and say() == nil and select('#', say()) == 0 and say(nil, 1) == nil and say(('x'):rep(100000)) == ('x'):rep(100000))", "big.lua");
    CHECK(refusal([&] { script.run("\nsay('no')", "bad.lua"); }).contains("not that"));
    CHECK(refusal([&] { script.run("x = = 1", "worse.lua"); }).contains("worse.lua:1"));
    script.run("local ok, why = pcall(say, 'no'); assert(not ok and why:find('not that'))", "caught.lua");
    bool stopped = false;
    try {
        script.run("while true do pcall(function() while true do end end) end", "endless.lua");
    } catch (const LuaTooLong&) {
        stopped = true;
    }
    CHECK(stopped);
    CHECK(refusal([&] { script.run("local t = {} for i = 1, 1e9 do t[i] = 'x' .. i end", "large.lua"); }).contains("memory"));
    CHECK(script.call(twice, {Value(1.5)}) == (std::vector<Value>{Value(1.5), Value(2.5)}));
    CHECK(calls.front() == "say0");
}

void values_cross() {
    const Value v = json(R"({"z": [], "a": {}, "m": {"y": 1, "x": 2.0}, "n": null, "l": [1, null, "3"]})");
    CHECK(unpacked(packed(v), v) == v);
    // Without a mark: as the schema has them, then as before, then by name.
    const Schema schema = Schema::parse(json(R"({"type": "object", "properties": {"q": {"type": "number"}, "b": {"type": "integer"}, "l": {"type": "array"}}})"));
    CHECK_SAME(line(unpacked(json(R"({"a": 1, "b": 2.0, "l": {}, "q": 3, "u": 4, "v": {}})"), json(R"({"v": 1, "u": 1})"), &schema)), R"({"q":3.0,"b":2,"l":[],"v":{},"u":4,"a":1})");
    // A mark counts more; what it names and is not there does not matter.
    CHECK_SAME(line(unpacked(Object{{"a", 1}, {"b", 2}, {"c", 3}, {std::string(kOrder), Array{"c", "gone", "b"}}}, Value(), &schema)), R"({"c":3,"b":2,"a":1})");
    // What was left alone is as before.
    CHECK_SAME(line(unpacked(json(R"({"x": {"p": 1}, "y": {"p": 2}})"), json(R"({"y": {"q": null, "p": 1}, "x": {"q": null, "p": 1}})"))), R"({"y":{"p":2},"x":{"q":null,"p":1}})");

    Value root = json(R"({"extensions": {"a/b": {"c": 1}}})");
    const Value before = root;
    CHECK(object_at(root, "/extensions/a~1b", false) != nullptr && !object_at(root, "/extensions/no", false) && parted("/x/a~1b").second == "a/b");
    object_at(root, "/more/inner", true);
    prune(root, "/more/inner", before);
    root = Value(root);
    object_at(root, "/extensions/a~1b", false)->erase("c");
    prune(root, "/extensions/a~1b", before);
    CHECK_SAME(line(root), R"({"extensions":{}})");  // that was there before
}

void objects() {
    small_game::Game game;
    ObjectIndex objects(game.known, game.targets);
    std::string ids;
    for (const auto& o : objects.all()) ids += o.id + "(" + o.type + " " + o.file_type + (o.model ? " model) " : ") ");
    CHECK_SAME(ids, "small:cat(pet bst model) small:Deep(item thg) small:oak(block thg) small:stick(other bst model) small:stick(item thg) ");
    CHECK(objects.find("small:oak") && !objects.find("small:deep") && !objects.find(""));
    CHECK(objects.find("small:stick")->name == "Stick" && objects.picture("small:stick"));
    const std::uint64_t first = objects.revision();
    objects.refresh();
    CHECK(objects.revision() == first);

    const ObjectGroups& sets = *game.known.object_groups.find("small.sets");
    CHECK(objects.groups(sets) == (std::vector<std::string>{"small:planks", "wood_kinds"}));
    CHECK(objects.members(sets, "#wood_kinds") == (std::vector<std::string>{"small:oak", "small:stick"}) && objects.members(sets, "wood_kinds").size() == 2);
    CHECK(objects.group_of(" #x") == &sets && !objects.group_of("small:oak"));
    CHECK_SAME(objects.describe("#wood_kinds"), "Any of #wood_kinds (2 members)\nsmall:oak\nsmall:stick");
    CHECK_SAME(objects.describe("#small:planks"), "Any of #small:planks (1 member)\nsmall:oak");
    CHECK_SAME(objects.describe("#none"), "#none (unknown dictionary: no THG declares it)");
    CHECK(objects.describe("small:oak") == "small:oak" && ObjectIndex::group_name("small:wooden__planks x") == "Wooden Planks X");

    const NumericIds &blocks = *objects.numbers_of("thg", " Block "), &items = *objects.numbers_of("thg", "item");
    CHECK(!objects.numbers_of("thg", "model") && !objects.numbers_of("bst", "block"));
    CHECK(objects.taken(blocks).size() == 2 && objects.taken(blocks)[0].object == "builtin:air" && objects.next_free(blocks) == 3);
    CHECK(objects.taken(items).size() == 1 && objects.next_free(items) == 1001);  // only what is right in the folder
    CHECK(objects.holder(items, 1000, "other") && objects.holder(items, 1000, "other")->object == "small:stick" && !objects.holder(items, 1000, " Small:Stick"));
    CHECK(!objects.holder(items, 1001, "") && !objects.holder(items, -1, ""));

    const auto red = objects.picture("small:oak");
    CHECK(red && red->width == 2 && red->pixels[0] == 200 && red->pixels[1] == 0);  // the first layer that is shown, alone
    CHECK(objects.picture("small:oak") == red && objects.picture("#small:planks") == red && objects.picture("#wood_kinds"));
    CHECK(!objects.picture("small:cat") && !objects.picture("#none") && !objects.picture("nobody"));

    CHECK(objects.json("data/rules.json")["a"].object() && objects.json("data/none.json").is_null());
    // What changes on disk is seen, and only that is another revision.
    small_game::put(game.folder / "game/data/none.json", "[1]");
    fs::remove(game.things / "items/sub/deep.thg");
    small_game::put_thing(game.things / "blocks/new.thg", R"({"objectId": "small:new", "objectName": "New", "objectType": "block", "props": {"number": 3}})", "model.omo", "x");
    CHECK(objects.all().size() == 5 && objects.find("small:Deep"));  // looked at a moment ago
    objects.refresh();
    CHECK(objects.revision() == first + 1 && !objects.find("small:Deep") && objects.find("small:new")->model && objects.next_free(blocks) == 4);
    CHECK(objects.json("data/none.json").array());
    game.targets.project_opened("another");
    CHECK(objects.all().empty() && objects.picture("small:oak") == nullptr);

    Recents recents;
    for (int i = 0; i < 14; ++i) recents.used("o" + std::to_string(i));
    recents.used("o5");
    recents.used("");
    recents.used(recents.all().back());
    CHECK(recents.all().size() == 12 && recents.all()[0] == "o2" && recents.all()[1] == "o5" && recents.all()[2] == "o13");
}

struct Open {
    small_game::Game game;
    ObjectIndex objects{game.known, game.targets};
    Forms forms{game.known, objects};
    AssetDocument stick{game.things_container(), game.things / "items/stick.thg", forms, objects};

    const AssetSection& section(const char* id) const { return game.section(id); }
    std::optional<Forms::Edit> draw(const char* id, Hands& hands) { return forms.draw(game.things_container(), section(id), stick.state(), hands); }
    // Draws it and puts what changed into the document, as the editor does.
    void use(const char* id, const std::string& press) {
        Hands hands;
        hands.press = {press};
        auto edit = draw(id, hands);
        CHECK(edit);
        if (edit) stick.edit(edit->label.empty() ? "usual" : edit->label, "", [&](AssetState& s) { s.forms[id] = edit->form; });
    }
};

void forms_of_a_document() {
    Open o;
    CHECK(o.forms.draws(o.section("small.drops")) && !o.forms.draws(o.section("small.props")));
    CHECK(o.forms.sections("thg", false).size() == 5 && o.forms.sections("thg", true).size() == 1 && o.forms.sections("omo", false).empty());
    const auto form = [&](const char* id) { return line(o.stick.state().forms.at(id)); };
    CHECK_SAME(form("small.props"), R"({"number":1000})");
    CHECK_SAME(form("small.drops"), R"({"lines":[{"chance":0.1,"min":1,"object":"small:oak"}],"names":["list","old"],"on":true})");

    // Written without an edit: the script's part as it writes it, everything else as it was.
    const auto written = [&] {
        AssetState s = o.stick.state();
        o.forms.write(o.game.things_container(), s);
        return s.manifest;
    };
    Value now = written();
    CHECK_SAME(line(now["extensions"]), R"({"small:play":{"props":{"number":1000},"drops":{"list":[{"object":"small:oak","min":1,"chance":0.1}],"rest":[]},"sets":["wood_kinds"]}})");
    CHECK_SAME(line(now["rendering"]) + line(now["strange"]), R"({"layer":"THIN"}[null,1.0,{"b":1,"a":null}])");

    Hands idle;
    CHECK(!o.draw("small.drops", idle) && idle.seen == (std::vector<std::string>{"checkbox Custom drops", "button Add", "button Clear"}));
    o.use("small.rendering", "Glow");
    CHECK_SAME(line(written()["rendering"]), R"({"glow":1.0,"layer":"THIN"})");
    o.use("small.drops", "Clear");
    CHECK_SAME(line(written().at_pointer("/extensions/small:play/drops")), R"({"list":[],"rest":[]})");
    o.use("small.drops", "Add");
    CHECK_SAME(form("small.drops"), R"({"lines":[{"chance":0.5,"min":1,"object":"small:oak"}],"names":["list","old"],"on":true})");
    CHECK(o.stick.history().undo_label() == "usual" && o.stick.unsaved());
    o.use("small.drops", "Custom drops");
    CHECK(o.stick.history().undo_label() == "Drops on or off" && written().at_pointer("/extensions/small:play/drops").is_null());
    CHECK(o.stick.history().undo() && o.stick.history().undo() && o.stick.history().undo());
    CHECK_SAME(form("small.drops"), R"({"lines":[{"chance":0.1,"min":1,"object":"small:oak"}],"names":["list","old"],"on":true})");
    CHECK(o.stick.history().redo() && o.stick.state().forms.at("small.drops")["lines"].array()->empty());

    // Taken away altogether, what held it goes too, but nothing that was there on its own.
    AssetState s = o.stick.state();
    s.manifest = json(R"({"extensions": {"small:play": {"props": {"number": 1}}}, "description": null})");
    s.forms = {{"small.props", Value()}};
    o.forms.write(o.game.things_container(), s);
    CHECK_SAME(line(s.manifest), R"({"extensions":{},"description":null})");
    s.manifest = json(R"({"description": null, "a": 1, "rendering": null})");
    s.forms = {{"small.drops", json(R"({"on": false, "lines": []})")}, {"small.rendering", json(R"({"layer": "X"})")}};
    o.forms.write(o.game.things_container(), s);
    CHECK_SAME(line(s.manifest), R"({"description":null,"a":1,"rendering":{"layer":"X"}})");
    // An older place is read, and given up when it is written.
    s.manifest = json(R"({"props": {"number": 5}, "drops": {"list": []}})");
    o.forms.load(o.game.things_container(), s);
    CHECK(s.forms.at("small.props")["number"].as_integer(0) == 5 && s.forms.at("small.drops")["on"].as_bool(false));
    o.forms.write(o.game.things_container(), s);
    CHECK_SAME(line(s.manifest), R"({"extensions":{"small:play":{"props":{"number":5},"drops":{"list":[],"rest":[]}}},"rendering":{"layer":"SOLID"}})");
}

void checks() {
    Open o;
    const AssetContainer& c = o.game.things_container();
    AssetState s = o.stick.state();
    CHECK(o.forms.check(c, o.section("small.drops"), s).empty() && o.forms.check(c, o.section("small.props"), s).empty() && o.forms.check(c, o.section("small.slow"), s).empty());
    s.forms["small.drops"] = json(R"({"on": true, "lines": [{"object": "a"}, {"object": ""}]})");
    CHECK_SAME(o.forms.check(c, o.section("small.drops"), s), "Drop 2 of small:stick has no object");
    s.forms["small.props"].set("number", -1);
    CHECK(o.forms.check(c, o.section("small.props"), s).contains("number"));
    s.forms["small.bad"] = json(R"({"n": 7})");
    CHECK_SAME(o.forms.check(c, o.section("small.bad"), s), "section 'Bad' failed to validate (see the log)");
}

void scripts_that_fail() {
    Open o;
    Hands hands;
    const std::size_t before = errors_logged();
    CHECK(refusal([&] { o.draw("small.bad", hands); }).contains("gone"));
    CHECK(refusal([&] { o.draw("small.bad", hands); }).contains("gone") && errors_logged() == before + 1);  // said once
    CHECK(refusal([&] { o.draw("small.props", hands); }).contains("no script"));
    // Its data stays as it was loaded, whatever it did to it before it failed.
    AssetState s = o.stick.state();
    s.manifest.find("extensions")->find("small:play")->set("bad", json(R"({"kept": 1})"));
    const auto failed = o.forms.write(o.game.things_container(), s);
    CHECK(failed.size() == 1 && failed.front()->id == "small.bad");
    CHECK_SAME(line(s.manifest.at_pointer("/extensions/small:play/bad")), R"({"kept":1})");
    // Nobody loses by that what was not touched; but what somebody changed there is not said to be saved.
    o.stick.edit("Rename", "", [](AssetState& a) { a.name = "Twig"; });
    CHECK_SAME(refusal([&] { o.stick.bytes(); }), "(nothing was refused)");
    o.stick.edit("Break", "", [](AssetState& a) { a.forms["small.bad"] = json(R"({"n": 8})"); });
    CHECK(refusal([&] { o.stick.bytes(); }).contains("section 'Bad' could not be written"));
    o.stick.history().undo();
    o.stick.history().undo();

    // One that never ends is stopped, a few times, and then not asked again until something is opened. That does not keep the asset from being saved.
    const auto draw_slow = [&] {
        const auto since = std::chrono::steady_clock::now();
        CHECK(refusal([&] { o.draw("small.slow", hands); }).contains("too long"));
        return std::chrono::steady_clock::now() - since;
    };
    for (int i = 0; i < 3; ++i) CHECK(draw_slow() > std::chrono::milliseconds(900));
    CHECK(draw_slow() < std::chrono::milliseconds(300));
    CHECK(o.forms.check(o.game.things_container(), o.section("small.slow"), o.stick.state()).empty() && !o.stick.problem());
    hands.press = {"Add"};
    CHECK(o.draw("small.drops", hands));  // the others are not harmed
    AssetState again = o.stick.state();
    o.forms.load(o.game.things_container(), again);
    CHECK(again.opened == o.stick.state().opened + 1);

    const auto refused = [](const char* forms) {
        small_game::Game game(forms);
        ObjectIndex objects(game.known, game.targets);
        return refusal([&] { const Forms f(game.known, objects); });
    };
    CHECK(refused("mason.form('drops', {})").contains("section small.rendering: no script has a form rendering"));
    CHECK(refused("mason.form('drops', {}) mason.form('drops', {})").contains("already there"));
    CHECK(refused("mason.form('drops')").contains("forms.lua:1"));
    CHECK(refused("local x = ").contains("forms.lua"));
}

// Everything `mason` offers, asked by a script.
void what_scripts_ask() {
    constexpr const char* kAsk = R"lua(
local function is(a, b) if a ~= b then error("is " .. tostring(a) .. ", not " .. tostring(b), 2) end end
for _, name in ipairs { "rendering", "bad", "slow", "widgets" } do mason.form(name, {}) end
mason.form("drops", { draw = function(ui, form, asset)
  local o = mason.objects
  is(asset.id, "small:stick") is(asset.model, false) is(#asset.states, 0) is(asset.exporting, false) is(asset.type, "item")
  local ids = {}
  for i, e in ipairs(o.list()) do ids[i] = e.id .. "/" .. e.type .. "/" .. e.file end
  is(table.concat(ids, " "), "small:cat/pet/bst small:Deep/item/thg small:oak/block/thg small:stick/other/bst small:stick/item/thg")
  local v = o.values { "/props", "/extensions/small:play/props" }
  is(#v, 3) is(v[2].id, "small:oak") is(v[2].value.weight, 1.5) is(math.type(v[2].value.number), "integer")
  is(#o.values "/nothing", 0)
  is(table.concat(o.groups(), " "), "small:planks wood_kinds")
  is(#o.members "wood_kinds", 2) is(#o.members "#wood_kinds", 2) is(#o.members "none", 0)
  is(known "#small:planks", "Any of #small:planks (1 member)\nsmall:oak")
  local n = o.number "item"
  is(n.title, "Items") is(n.next, 1001) is(n.taken[1].object, "small:stick") is(n.taken[1].number, 1000)
  is(o.number "model", nil)
  is(o.holder("item", 1000, "x").object, "small:stick") is(o.holder("item", 1000, "small:stick"), nil)
  is(#o.recent(), 0) o.used "small:oak" is(o.recent()[1], "small:oak")
  is(next(o.json("data/rules.json").a), nil) is(o.json "no.json", nil)
  local r = o.revision() o.refresh() is(o.revision(), r)
  is(pcall(o.nothing), false)
  is(table.concat(mason.names(mason.object({ "c", "x", "a" }, { a = 1, b = 2, c = 3 })), ""), "cab")
  is(table.concat(mason.names { b = 1, a = 2 }, ""), "ab")
  is(io, nil) is(os, nil) is(require, nil)
  -- Two results, and those of a strip.
  local text, entered = ui.input("i", "a", nil, true)
  is(text, nil) is(entered, false)
  local use = ui.strip("s", 10, 10, { { id = "p", x = 0, y = 0, w = 1, h = 1, paint = function() error "not without a painter" end } })
  is(use.hovered, nil)
  ui.text "done"
end })
)lua";
    const small_game::Game game(kAsk);
    ObjectIndex objects(game.known, game.targets);
    Forms forms(game.known, objects);
    AssetDocument stick(game.things_container(), game.things / "items/stick.thg", forms, objects);
    struct Nothing final : FormUi {
        std::string last;
        Value call(std::string_view what, const std::vector<Value>&) override { return last = what, Value(); }
    } ui;
    CHECK_SAME(refusal([&] { forms.draw(game.things_container(), game.section("small.drops"), stick.state(), ui); }), "(nothing was refused)");
    CHECK(ui.last == "text" && objects.recents.all().size() == 1);
}

}  // namespace

int main() {
    a_script();
    values_cross();
    objects();
    forms_of_a_document();
    checks();
    scripts_that_fail();
    what_scripts_ask();
    if (failures) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures ? 1 : 0;
}
