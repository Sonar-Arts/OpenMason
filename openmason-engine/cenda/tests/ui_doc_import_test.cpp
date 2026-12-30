// A game's documents (mui_document_*, mui_open_document in mason/ui.h): imported from its content by path, refused with every reason,
// running with assets they find themselves, replaced in place, and with the compiled graphs of their export for as long as those fit.
#include "ui_doc_rig.hpp"

#include "mason/ui.h"

#include <memory>

using namespace doc_rig;

namespace {

std::vector<uint8_t> encoded(const Value& v) {
    std::vector<uint8_t> out;
    if (!v.is_null()) mason::ui::encode(v, out);
    return out;
}
Value decoded(const uint8_t* bytes, int64_t length) {
    if (bytes == nullptr || length <= 0) return {};
    std::size_t at = 0;
    return mason::ui::decode({bytes, static_cast<std::size_t>(length)}, at, mason::ui::kDocumentDepth);
}

// What a game ships, by path.
struct Content {
    std::map<std::string, std::string> files;
    std::vector<std::string> read, log;
    std::vector<uint8_t> answer;

    static int64_t ask(void* user, const char* question, const uint8_t* in, int64_t length, const uint8_t** out) {
        auto& self = *static_cast<Content*>(user);
        const std::string q = question;
        const Value about = decoded(in, length);
        if (q == "script_log") self.log.push_back(text(item(about, 1)));
        if (q != "read") return 0;
        self.read.push_back(text(about));
        const auto file = self.files.find(text(about));
        if (file == self.files.end()) return 0;
        self.answer = encoded(file->second == "broken disk" ? Value(obj("failed", "I/O error")) : Value(file->second));
        *out = self.answer.data();
        return static_cast<int64_t>(self.answer.size());
    }
};

struct Close {
    void operator()(mui_document* d) const { mui_document_release(d); }
    void operator()(mui_instance* ui) const { mui_close(ui); }
};
using DocumentPtr = std::unique_ptr<mui_document, Close>;
using InstancePtr = std::unique_ptr<mui_instance, Close>;

const Value kLayout = obj("folder", "ui/", "containers", Array());

DocumentPtr load(Content& content, const Value& setup, Value& report) {
    Object all = *setup.object();
    all.emplace_back("content", kLayout);
    const auto in = encoded(all);
    const uint8_t* out = nullptr;
    int64_t length = 0;
    DocumentPtr made(mui_document_load(in.data(), static_cast<int64_t>(in.size()), Content::ask, &content, &out, &length));
    report = decoded(out, length);
    return made;
}
DocumentPtr screen_in(Content& content, const std::string& id, Value& report) {
    return load(content, obj("path", "ui/t/ui/" + id + ".omui", "name", id, "id", "t:ui/" + id), report);
}

InstancePtr open(mui_document& document, Content& content, const Value& setup, Value& report) {
    const auto in = encoded(setup);
    const mui_host host{&content, Content::ask};
    const uint8_t* out = nullptr;
    int64_t length = 0;
    InstancePtr made(mui_open_document(&document, in.data(), static_cast<int64_t>(in.size()), &host, &out, &length));
    report = decoded(out, length);
    return made;
}

Value call(mui_instance& ui, const char* operation, const Array& arguments = {}) {
    const auto in = encoded(arguments);
    const uint8_t* out = nullptr;
    const int64_t length = mui_call(&ui, operation, in.data(), static_cast<int64_t>(in.size()), &out);
    if (length < 0) throw std::runtime_error(mui_last_error());
    return decoded(out, length);
}
Value find(mui_instance& ui, const std::string& key) { return call(ui, "find", arr(key)); }
std::string shown(mui_instance& ui, const std::string& key) { return text(call(ui, "prop", arr(find(ui, key), "text"))); }
Value styled(mui_instance& ui, const std::string& key, const std::string& property) {
    call(ui, "resolve_styles");
    return get(get(call(ui, "style", arr(find(ui, key))), "values"), property);
}

// "ERROR UNKNOWN_DATA_SOURCE document.json /root/dataSource: ..."
Strings lines(const Value& findings) {
    Strings out;
    if (const Array* all = findings.array()) for (const Value& f : *all) out.push_back(text(item(f, 0)) + " " + text(item(f, 1)) + " " + text(item(f, 2)) + " " + text(item(f, 3)) + ": " + text(item(f, 4)));
    return out;
}
bool any(const Strings& all, std::string_view part) {
    for (const std::string& s : all) if (s.find(part) != std::string::npos) return true;
    return false;
}

std::string omui(const Doc& d) { return text(mua("omui_write", arr(d.archive()))); }
Value shared(const std::string& id, const std::string& kind) {
    return obj("id", id, "kind", kind, "sha256", std::string(64, '0'), "size", 0, "mode", "shared", "requires", Array());
}
Doc with_rows(Doc d, const std::vector<Value>& rows) {
    d.dependencies = obj("dependencies", Array(rows.begin(), rows.end()));
    return d;
}

const Value kOffer = obj("uiApi", 1, "layoutSemantics", arr("flex-1"), "hostApis", obj("t:game", 2), "providers", Object(), "roots",
                         obj("session", obj("contract", "t:game"), "other", obj("contract", "t:other")));

// A card with a title of its own colour, from a shared sheet, in a component file.
Content game() {
    Content c;
    c.files["ui/t/ui/theme.uss.json"] = R"({"id":"t:ui/theme","rules":[{"selector":".title","style":{"color":"#102030"}}],"states":[],"variables":{}})";
    c.files["ui/t/ui/card.omui"] = omui(with_rows(component("t:ui/card", box("frame").kids(label("title", "card").cls("title")), contract({})), {}));
    c.files["ui/t/ui/menu.omui"] = omui(with_rows(screen("t:ui/menu", box("root").kids(label("hello", "hi").cls("title"), inst("card", "t:ui/card")), list("t:ui/theme")),
                                                  {shared("t:ui/card", "component"), shared("t:ui/theme", "stylesheet")}));
    return c;
}

}  // namespace

CASE(a_screen_opens_by_its_path_and_finds_what_it_refers_to) {
    Content content = game();
    Value report;
    const DocumentPtr document = screen_in(content, "menu", report);
    CHECK(document != nullptr, mui_last_error());
    if (document == nullptr) return;
    CHECK_EQ("t:ui/menu", get(report, "id"));
    CHECK(any(lines(get(report, "findings")), "HASH_MISMATCH"), "drift of a shared file is a warning");

    const InstancePtr ui = open(*document, content, obj("offer", kOffer), report);
    CHECK(ui != nullptr, mui_last_error());
    if (ui == nullptr) return;
    CHECK_NULL(report);
    CHECK_EQ("hi", shown(*ui, "hello"));
    CHECK_EQ("card", shown(*ui, "card/title"), "from the component's file");
    CHECK_EQ("#102030", styled(*ui, "hello", "color"), "from the shared sheet");
}

CASE(what_is_wrong_with_a_screen_is_reported) {
    Content content = game();
    Value report;
    CHECK(screen_in(content, "nothing", report) == nullptr);
    CHECK(get(report, "missing").is_true());
    CHECK_EQ("no shipped UI document ui/t/ui/nothing.omui", get(report, "what"));

    content.files["ui/t/ui/renamed.omui"] = content.files["ui/t/ui/menu.omui"];
    CHECK(screen_in(content, "renamed", report) == nullptr);
    CHECK_EQ("Screen renamed has the wrong id", get(report, "what"));
    CHECK_EQ(list("ERROR INCONSISTENT_MANIFEST manifest.json /documentId: ui/t/ui/renamed.omui declares t:ui/menu, expected t:ui/renamed"), lines(get(report, "findings")));

    content.files["ui/t/ui/junk.omui"] = "no zip";
    CHECK(screen_in(content, "junk", report) == nullptr);
    CHECK(!lines(get(report, "findings")).empty());

    content = game();
    content.files.erase("ui/t/ui/card.omui");
    CHECK(screen_in(content, "menu", report) == nullptr, "the export is blocked: a shared asset is not there");
    CHECK(any(lines(get(report, "findings")), "t:ui/card"));
}

CASE(a_screen_is_refused_when_its_assets_went_away) {
    Content content = game();
    Value report;
    const DocumentPtr document = screen_in(content, "menu", report);
    content.files.erase("ui/t/ui/theme.uss.json");
    CHECK(open(*document, content, obj("offer", kOffer), report) == nullptr);
    CHECK_EQ("t:ui/menu", get(report, "id"));
    CHECK(any(lines(get(report, "findings")), "ERROR"));
    CHECK(any(lines(get(report, "findings")), "t:ui/theme"));

    CHECK(open(*document, content, obj("hud", false), report) != nullptr, "without an offer nothing is checked");

    content.files["ui/t/ui/theme.uss.json"] = "broken disk";
    CHECK(open(*document, content, obj("offer", kOffer), report) == nullptr);
    CHECK(any(lines(get(report, "findings")), "I/O error"));
}

CASE(a_host_that_lacks_something_refuses) {
    Content content;
    const auto opens = [&](const Doc& d, Value& report) {
        const DocumentPtr document = load(content, obj("json", text(mua("json_write", arr(d.archive())))), report);
        if (document == nullptr) throw std::runtime_error(mui_last_error());
        return open(*document, content, obj("offer", kOffer), report) != nullptr;
    };
    Value report;
    CHECK(opens(declare(screen("t:ui/a", label("x", "").bind("prop:text", "session.name")), list("ui-data"), list("t:game@2")), report));

    CHECK(!opens(declare(screen("t:ui/a", box("root").kids(label("x", "").bind("prop:text", "weather.now"))), list("ui-data"), list("t:game@2")), report));
    CHECK_EQ(list("ERROR UNKNOWN_DATA_SOURCE document.json /root/children/0/bindings/0/path: data root 'weather' (weather.now) is not provided by this host"),
             lines(get(report, "findings")));

    CHECK(!opens(declare(screen("t:ui/a", box("root").data("other")), list("ui-data"), list("t:game@2")), report));
    CHECK_EQ(list("ERROR UNDECLARED_HOST_API document.json /root/dataSource: 'other' belongs to host contract t:other, which the manifest does not list in hostApis; the document may not observe it"),
             lines(get(report, "findings")));

    CHECK(!opens(declare(screen("t:ui/a", box("root")), {}, list("t:game@3")), report));
    CHECK(any(lines(get(report, "findings")), "Requires host API t:game v3; host has v2"));
}

CASE(another_version_takes_its_place) {
    Content content = game();
    Value report;
    const DocumentPtr first = screen_in(content, "menu", report);
    const InstancePtr ui = open(*first, content, obj("offer", kOffer), report);
    const Value hello = find(*ui, "hello");
    call(*ui, "set_state", arr(hello, "hover", true));

    content.files["ui/t/ui/theme.uss.json"] = R"({"id":"t:ui/theme","rules":[{"selector":".title","style":{"color":"#405060"}}],"states":[],"variables":{}})";
    content.files["ui/t/ui/menu.omui"] = omui(with_rows(screen("t:ui/menu", box("root").kids(label("hello", "again").cls("title")), list("t:ui/theme")), {shared("t:ui/theme", "stylesheet")}));
    const DocumentPtr second = screen_in(content, "menu", report);
    const auto offer = encoded(kOffer);
    const uint8_t* out = nullptr;
    CHECK_EQ(0, mui_replace_document(ui.get(), second.get(), offer.data(), static_cast<int64_t>(offer.size()), &out));
    CHECK_EQ("again", shown(*ui, "hello"));
    CHECK_EQ("#405060", styled(*ui, "hello", "color"));
    CHECK(item(call(*ui, "fact", arr(find(*ui, "hello"), "states")), 0) == Value("hover"), "it keeps its state");
    CHECK_NULL(find(*ui, "card/title"));

    // One that cannot run leaves the present one alone.
    Content broken = game();
    broken.files["ui/t/ui/menu.omui"] = omui(declare(screen("t:ui/menu", label("hello", "never")), {}, list("t:unknown@1")));
    const DocumentPtr third = screen_in(broken, "menu", report);
    const int64_t length = mui_replace_document(ui.get(), third.get(), offer.data(), static_cast<int64_t>(offer.size()), &out);
    CHECK(length > 0);
    CHECK(any(lines(get(decoded(out, length), "findings")), "t:unknown"));
    CHECK_EQ("again", shown(*ui, "hello"));
}

// --- The compiled graphs of an export --------------------------------------------------------------------------------------

namespace {

const std::string kOne = "local M = {}\n---@return string text\nfunction M.word() return \"fresh\" end\nreturn M\n";
// The same function with another signature: a new optional parameter.
const std::string kTwo = "local M = {}\n---@param suffix string?\n---@return string text\nfunction M.word(suffix) return \"fresh\" .. (suffix or \"\") end\nreturn M\n";

Doc with_graph(const std::string& lua) {
    const auto node = [](const char* id, const char* kind, const Value& props) {
        return obj("id", id, "kind", kind, "kindVersion", 1, "x", 0, "y", 0, "inputs", Object(), "props", props);
    };
    const auto edge = [](const char* from, const char* port, const char* to, const char* into) {
        return obj("fromNode", from, "fromPort", port, "toNode", to, "toPort", into);
    };
    return screen("t:ui/derived", box("root").kids(N("go", "Button"), label("out", ""))).with_code(lua)
        .with_graph(obj("id", "g", "variables", Array(), "functions", Array(), "nodes",
            arr(node("call", "lua:call", obj("function", "word")), node("click", "ui:event.click", obj("target", "go")), node("show", "ui:element.set-text", obj("target", "out"))),
            "edges", arr(edge("click", "then", "call", "exec"), edge("call", "then", "show", "exec"), edge("call", "text", "show", "text"))));
}

// Its export with the Lua that was compiled for `built`, marked so that it says when it runs.
std::string shipping(const Doc& now, const Doc& built) {
    Value derived = item(mua("graph_derived", arr(obj("document", built.archive(), "components", Object(), "scripts", Object()))), 0);
    std::string lua = text(get(derived, "bytes"));
    const std::string start = "local G, F, H = {}, {}, {}";
    lua.replace(lua.find(start), start.size(), start + "\nui.log(\"from cache\")");
    const Object row = obj("name", get(derived, "name"), "kind", get(derived, "kind"), "source", get(derived, "source"), "bytes", lua, "compiler", get(derived, "compiler"),
                           "compilerVersion", get(derived, "compilerVersion"));
    return text(mua("sbui_write", arr(get(mua("sbui_export", arr(now.archive(), obj("derived", arr(row)))), "archive"))));
}

struct Ran {
    bool cached;
    Strings problems;
};
Ran run_shipped(const Doc& now, const Doc& built, bool trusted) {
    Content content;
    Value report;
    const DocumentPtr document = load(content, obj("bytes", shipping(now, built), "exported", true), report);
    if (document == nullptr) throw std::runtime_error(mui_last_error());
    const InstancePtr ui = open(*document, content, obj("trustDerived", trusted), report);
    call(*ui, "scripts_load");
    call(*ui, "scripts_open");
    Ran out{any(content.log, "from cache"), {}};
    if (const Value found = call(*ui, "script_diagnostics"); found.array() != nullptr) for (const Value& d : *found.array()) out.problems.push_back(text(item(d, 5)));
    call(*ui, "metrics", arr(200, 100, 1, 1));
    call(*ui, "put_style", arr(find(*ui, "go"), "local", "width", 50));
    call(*ui, "put_style", arr(find(*ui, "go"), "local", "height", 20));
    call(*ui, "update");
    call(*ui, "pointer_move", arr(5, 5));
    call(*ui, "pointer_down", arr(5, 5, 0, 0));
    call(*ui, "pointer_up", arr(5, 5, 0, 0));
    CHECK_EQ("fresh", shown(*ui, "out"), "either way the graph works");
    return out;
}

}  // namespace

CASE(a_host_that_does_not_trust_them_never_runs_shipped_graphs) { CHECK(!run_shipped(with_graph(kOne), with_graph(kOne), false).cached); }

CASE(a_current_one_runs_as_shipped) {
    const Ran r = run_shipped(with_graph(kOne), with_graph(kOne), true);
    CHECK(r.cached);
    CHECK_EQ(Strings(), r.problems);
}

CASE(one_built_against_other_lua_signatures_is_compiled_again) {
    const Ran r = run_shipped(with_graph(kTwo), with_graph(kOne), true);
    CHECK(!r.cached);
    CHECK(any(r.problems, "against other Lua signatures or signal contracts; compiled it again"), show(r.problems));
}
