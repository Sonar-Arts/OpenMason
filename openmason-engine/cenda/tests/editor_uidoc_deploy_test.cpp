// UI documents and the game they are for (apps/editor uidoc/): what it says about an export, copying into its resources, and what is
// known to be wrong with a document.

#include "editor_uidoc_files.hpp"
#include "uidoc/diagnostics.hpp"

#include <algorithm>

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::test;
using ui::DependencyKind;

namespace {

const fs::path kSamples = fs::path(UI_DOCUMENTS) / "omui";
constexpr const char* kPanel = "UI/test/ui/textures/panel.png";
// The smallest PNG header there is: its size is all that is looked at.
std::string png(char last) { return std::string("\x89PNG\r\n\x1A\n\0\0\0\rIHDR\0\0\0\2\0\0\0\2\x08\6\0\0\0", 29) + last; }

std::shared_ptr<author::Host> host() {
    auto h = std::make_shared<author::Host>();
    h->layout_semantics = {"flex-1"};
    h->host_apis = {{"stonebreak:session", 1}, {"stonebreak:screen.pause", 1}, {"stonebreak:network.resync", 1}};
    author::Host::Root session;
    session.contract = "stonebreak:session";
    h->roots.emplace("session", session);
    return h;
}

uidoc::Command binds(const std::string& id, const std::string& path) {
    return change_node(id, [path](ui::Node& n) {
        ui::Binding b;
        b.target = "prop:text";
        b.path = path;
        n.bindings.push_back(b);
    });
}

// A screen "test:ui/screens/hud" that shows a picture of the project.
struct Hud {
    explicit Hud(const Folder& f) : editor(f, &game), content(f.path / "game/ui/content/UI") {
        game.host = host();
        game.content = "/ui/content/UI/";
        put_file(f.path / "project" / kPanel, png('1'));
        doc = editor.documents.create(Template::blank_screen, "test:ui/screens/hud", "HUD");
        CHECK(doc->execute({"Picture", [this](Edit& e) {
                                e.doc.dependencies.rows.push_back(editor.project.shared_row("test:ui/textures/panel", DependencyKind::kImage, editor.project.root() / kPanel));
                                e.change("root", [](ui::Node& n) { n.style.insert_or_assign("background-image", "test:ui/textures/panel"); });
                            }}));
    }
    Deploy plan() const { return editor.documents.plan_deploy(*doc, false, content.parent_path().parent_path().parent_path()); }

    Game game;
    Editor editor;
    fs::path content;
    UiDocumentPtr doc;
};

std::string refusal(const Deploy& d, bool overwrite) {
    try {
        write_deploy(d, overwrite);
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    return {};
}

void a_deploy_copies_the_document_and_what_it_needs() {
    const Folder f;
    Hud h(f);
    const Deploy first = h.plan();
    CHECK(first.screen == "hud" && first.check.runnable() && first.files.size() == 2 && first.conflicts().empty() && first.notes.empty());
    for (const std::string& line : first.check.lines()) std::fprintf(stderr, "%s\n", line.c_str());
    CHECK(write_deploy(first, false).size() == 2);
    const fs::path screen = h.content / "test/ui/screens/hud.omui", panel = h.content / "test/ui/textures/panel.png";
    CHECK(same(on_disk(screen), h.doc->archive()) && content_of(panel) == png('1'));
    CHECK(write_deploy(h.plan(), false).empty());  // it is all there

    put_file(f.path / "project" / kPanel, png('2'));
    const Deploy again = h.plan();
    CHECK(again.conflicts().size() == 1);
    CHECK(refusal(again, false) == "Not deployed: these game files exist with different content: [panel.png] (confirm to replace them)" && content_of(panel) == png('1'));
    CHECK(write_deploy(again, true) == std::vector<fs::path>{normalized(panel)} && content_of(panel) == png('2'));

    // From the game's own file only the check is left.
    const UiDocumentPtr own = h.editor.documents.open(screen).document;
    CHECK(own && own != h.doc);
    const Deploy in_place = h.editor.documents.plan_deploy(*own, false, f.path / "game");
    CHECK(in_place.notes == std::vector<std::string>{"in place: the game reads this document's own file (save it to update the game)"} && write_deploy(in_place, false).empty());

    h.game.content.clear();
    CHECK(!h.editor.documents.can_deploy());
    try {
        h.plan();
        CHECK(false);
    } catch (const std::runtime_error& e) {
        CHECK(std::string(e.what()) == "The project has no game target that ships UI documents");
    }
}

void what_the_game_would_refuse_is_not_deployed() {
    const Folder f;
    Hud h(f);
    CHECK(h.doc->execute(add_node("label")) && h.doc->execute(binds("label", "nosuchroot.value")));
    const Documents::Exported e = h.editor.documents.export_to(*h.doc, f.path / "hud.sbui", false);
    CHECK_EMPTY(e.error);
    CHECK(e.check && !e.check->runnable());
    CHECK(e.check && e.check->lines() == std::vector<std::string>{"error: data root 'nosuchroot' (nosuchroot.value) is not provided by this host"});
    CHECK(refusal(h.plan(), true) == "Not deployed: the game would refuse this screen: error: data root 'nosuchroot' (nosuchroot.value) is not provided by this host");
    CHECK(!fs::exists(f.path / "game"));

    // Without a game that runs documents.
    const author::SbuiArchive sbui = author::export_sbui(h.doc->archive(), {}).archive;
    const HostCheck none = check_export(sbui, {}, Game{});
    CHECK(none.lines() == std::vector<std::string>{"error: The project has no game target with a UI host"});
}

std::vector<std::string> problems(const author::Archive& a, const author::Host& h, const author::DocumentSource& components = {}) {
    std::vector<std::string> out;
    for (const ui::Finding& f : check_activation(a, a.manifest, components, h).list) out.push_back(std::string(f.is_error() ? "error " : "") + f.code + " " + f.entry + f.pointer);
    return out;
}

void what_a_document_needs_of_its_host() {
    const author::Archive pause = on_disk(kSamples / "pause_menu.omui");
    const auto offers = host();
    CHECK(problems(pause, *offers).empty());
    offers->host_apis.erase("stonebreak:network.resync");  // it can do without
    CHECK(problems(pause, *offers) == std::vector<std::string>{"UNSUPPORTED_HOST_API manifest.json/hostApis"});
    offers->host_apis.erase("stonebreak:screen.pause");
    CHECK(problems(pause, *offers).back() == "error UNSUPPORTED_HOST_API manifest.json/hostApis");

    author::Archive a = make_document(Template::blank_screen, "t:ui/x", "X");
    UiDocument d(a, UiDocument::Origin::fresh);
    CHECK(d.execute(add_node("panel", "Box")) && d.execute(change_node("panel", [](ui::Node& n) { n.data_source = "furnace"; })));
    CHECK(d.execute(add_node("a", "Label", "panel")) && d.execute(binds("a", "session.online")) && d.execute(binds("a", ".relative")));
    CHECK(problems(d.archive(), *host()) == (std::vector<std::string>{"error UNKNOWN_DATA_SOURCE document.json/root/children/0/dataSource",
                                                                     "error UNDECLARED_HOST_API document.json/root/children/0/children/0/bindings/0/path"}));
    CHECK(d.execute({"Declare", [](Edit& e) { e.doc.manifest.host_apis = {{"stonebreak:session", 1}}; }}));
    CHECK(d.execute(change_node("panel", [](ui::Node& n) { n.data_source.clear(); })) && problems(d.archive(), *host()).empty());

    // A component counts where it is used, also in a slot, and one that contains itself is walked once.
    CHECK(d.execute({"Use", [](Edit& e) {
                         auto use = std::make_shared<ui::Node>(*make_node("use", "Instance"));
                         use->instance.emplace().component = "t:ui/c";
                         auto inner = std::make_shared<ui::Node>(*make_node("inner", "Label"));
                         inner->data_source = "lost";
                         use->instance->slots["body"] = {inner};
                         e.set_root(insert(e.root(), {"root", "", kLast}, use));
                     }}));
    const auto component = std::make_shared<author::Archive>(make_document(Template::blank_component, "t:ui/c", "C"));
    auto root = std::make_shared<ui::Node>(*component->document.root);
    root->data_source = "gone";
    root->children = {d.archive().document.root->children.back()};
    component->document.root = root;
    const auto found = problems(d.archive(), *host(), {[&](const std::string&) { return component; }, {}});
    CHECK(found == (std::vector<std::string>{"error UNKNOWN_DATA_SOURCE document.json/root/children/1/instance/slots/body/0/dataSource",
                                             "error UNKNOWN_DATA_SOURCE component t:ui/c document.json/root/dataSource",
                                             "error UNKNOWN_DATA_SOURCE component t:ui/c document.json/root/children/0/instance/slots/body/0/dataSource"}));
}

void what_is_wrong_with_a_document() {
    const Folder f;
    Editor e(f);
    Diagnostics diagnostics(e.project);
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, "test:ui/x", "X");
    CHECK(diagnostics.of(d->shared_archive(), nullptr).empty());
    CHECK(d->execute(add_node("a")) && d->execute(change_node("a", [](ui::Node& n) { n.style.insert_or_assign("background-image", "test:ui/none"); })));
    CHECK(d->execute({"Script", [](Edit& edit) {
                          edit.doc.scripts["main"] = "local x = 1\nlocal y = = 2";
                          author::Dependency row;
                          row.id = "test:ui/lost";
                          row.sha256 = author::Bytes("lost").sha256();
                          edit.doc.dependencies.rows.push_back(row);
                      }}));
    Running running{1, {{ui::Diagnostic::Severity::kWarning, "SLOW", "a", "It is slow"}}, [](const std::string&) { return true; }};
    const std::vector<Trouble> all = diagnostics.of(d->shared_archive(), &running);
    const auto of = [&](Trouble::Source s) {
        std::vector<Trouble> out;
        std::ranges::copy_if(all, std::back_inserter(out), [&](const Trouble& t) { return t.source == s; });
        return out;
    };
    const auto format = of(Trouble::Source::format), assets = of(Trouble::Source::assets), runtime = of(Trouble::Source::runtime), script = of(Trouble::Source::script);
    CHECK(format.size() == 1 && format[0].element == "a" && format[0].detail.starts_with("document.json/root/children/0/"));
    CHECK(assets.size() == 1 && assets[0].message.contains("test:ui/lost") && assets[0].element.empty());
    CHECK(runtime.size() == 1 && runtime[0].element == "a" && runtime[0].detail == "SLOW" && runtime[0].severity == Trouble::Severity::warning);
    CHECK(script.size() == 1 && script[0].line == 2 && script[0].script == "main" && script[0].detail == "main.lua:2" && !script[0].message.starts_with("main.lua"));

    running.diagnostics.clear();
    CHECK(diagnostics.of(d->shared_archive(), &running).size() == all.size());  // asked again only when told
    diagnostics.invalidate();
    CHECK(diagnostics.of(d->shared_archive(), &running).size() == all.size() - 1);

    CHECK(element_at(d->archive(), "/root/children/0/style/width") == "a" && element_at(d->archive(), "/root/children/7") == "root");
    CHECK(element_at(d->archive(), "/root") == "root" && element_at(d->archive(), "/styleSheets/0").empty());
}

}  // namespace

int main() {
    a_deploy_copies_the_document_and_what_it_needs();
    what_the_game_would_refuse_is_not_deployed();
    what_a_document_needs_of_its_host();
    what_is_wrong_with_a_document();
    return failures == 0 ? 0 : 1;
}
