// Ops on what a UI document depends on (apps/editor uidoc/op_assets.hpp; OpenMason #210): rows, embedding, sprite sheets, graphs and state
// machines, with the files of a project that are written and put back; components of the project inside each other; and what a tool reads of
// elements that are laid out.

#include "omui.hpp"
#include "uidoc/images.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/op_assets.hpp"
#include "uidoc/op_batch.hpp"
#include "uidoc/screen.hpp"
#include "uidoc/templates.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

using Strings = std::vector<std::string>;
constexpr const char* kPanel = "test:ui/textures/panel";
constexpr const char* kPanelFile = "UI/test/ui/textures/panel.png";

// What says that it is a PNG of 4x4 pixels; `mark` makes files that differ.
std::string png(char mark) {
    using namespace std::string_literals;
    return "\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\0\x04\0\0\0\x04\x08\x06\0\0\0"s + std::string(4, mark);
}

struct Project {
    fs::path folder;
    ProjectContext context{[this] { return folder; }};
    std::optional<UiDocument> doc = {};
    std::optional<OpBatch> batch = {};

    explicit Project(const char* name) : folder(fs::temp_directory_path() / ("editor_uidoc_op_assets_" + std::string(name))) {
        fs::remove_all(folder);
        file(kPanelFile, png('a'));
        show(make_document(Template::blank_screen, "test:ui/screens/s", "S"));
    }
    ~Project() {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    Project(const Project&) = delete;
    Project& operator=(const Project&) = delete;

    void show(author::Archive a) {
        author::infer_features(a);
        doc.emplace(std::move(a), UiDocument::Origin::fresh);
        doc->set_folder(context.folder());
    }
    fs::path at(const std::string& relative) const { return folder / author::path_from(relative); }
    void file(const std::string& relative, const std::string& bytes) const {
        fs::create_directories(at(relative).parent_path());
        author::write_file(at(relative), bytes);
    }
    OpSources sources() {
        return {[this](const std::string& id) { return context.component_rows(id); }, [this](const std::string& id) { return context.component_archive(id); }, &context};
    }
    bool tries(std::string_view json) {
        batch = OpBatch::parse_text(json);
        return doc->execute(batch->command(sources()));
    }
    void run(std::string_view json) {
        if (tries(json)) return;
        std::fprintf(stderr, "refused: %s\n", doc->message.c_str());
        ++failures;
    }
    bool refuses(std::string_view json, std::string_view why) {
        const ArchivePtr before = doc->shared_archive();
        if (tries(json) || doc->shared_archive() != before) return false;
        if (doc->message.contains(why)) return true;
        std::fprintf(stderr, "%s\n", doc->message.c_str());
        return false;
    }
    const author::Dependency* row(std::string_view id) const { return doc->archive().dependencies.find(id); }
};

void rows() {
    Project p("rows");
    p.run(R"({"ops":[{"op":"add_dependency","path":"UI/test/ui/textures/panel.png","optional":true},{"op":"set_dependency","id":"test:ui/textures/panel","license":"CC0"}]})");
    const author::Dependency* row = p.row(kPanel);
    CHECK(row != nullptr);
    if (row == nullptr) return;
    CHECK(row->kind == ui::DependencyKind::kImage && !row->embedded() && row->source_hint == kPanelFile && row->optional && row->license == "CC0");
    CHECK(p.doc->steps().undo_labels().size() == 1);
    author::write_omui(p.doc->archive());
    CHECK(p.refuses(R"([{"op":"set_dependency","id":"test:ui/textures/panel","fallback":"No Id"}])", "'No Id' is not a dependency id (namespace:path, lowercase)"));
    CHECK(p.refuses(R"([{"op":"set_dependency","id":"test:nope"}])", "'test:nope' is not a dependency of this document; rows: [test:ui/textures/panel]"));
    CHECK(p.refuses(R"([{"op":"add_dependency","path":"UI/test/ui/textures/panel.png","kind":"font"}])", "is already listed as a image dependency"));

    p.run(R"([{"op":"create","type":"Box","id":"bg","style":{"width":10,"height":10,"background-image":"test:ui/textures/panel"}}])");
    CHECK(p.refuses(R"([{"op":"remove_dependency","id":"test:ui/textures/panel"}])", "'test:ui/textures/panel' is still used by the document's content (pass force:true"));
    p.run(R"([{"op":"delete","keys":"bg"},{"op":"remove_dependency","id":"test:ui/textures/panel"}])");
    CHECK(p.row(kPanel) == nullptr);

    CHECK(p.refuses(R"([{"op":"add_dependency","path":"../outside.png"}])", "'../outside.png' is outside the project"));
    CHECK(p.refuses(R"([{"op":"add_dependency","path":"UI/none.png"}])", "No project file 'UI/none.png'"));
    CHECK(p.refuses(R"([{"op":"add_dependency","id":"test:ui/none","kind":"texture"}])", "No texture 'test:ui/none' in the project or the game's packaged assets"));
    CHECK(p.refuses(R"([{"op":"add_dependency","id":"test:ui/none"}])", "add_dependency by id needs kind (texture, sprites, image, component, stylesheet, script, font, sound)"));
    CHECK(p.refuses(R"([{"op":"add_dependency","id":"test:ui/none","kind":"bogus"}])", "Unknown kind 'bogus'; kinds: texture, "));
    p.run(R"([{"op":"add_dependency","id":"test:ui/textures/panel","kind":"IMAGE"}])");
    CHECK(p.row(kPanel) != nullptr && p.row(kPanel)->source_hint == kPanelFile);
    try {
        OpBatch::parse_text(R"([{"op":"add_dependency"}])");
        CHECK(false);
    } catch (const BadOps& e) {
        CHECK(std::string_view(e.what()) == "add_dependency: give path (a project file) or id + kind");
    }
}

void files_go_with_the_step() {
    Project p("files");
    p.run(R"([{"op":"add_dependency","path":"UI/test/ui/textures/panel.png","embed":true}])");
    const author::Dependency* row = p.row(kPanel);
    CHECK(row != nullptr && row->embedded() && p.doc->archive().assets.contains(*row->entry));

    fs::remove(p.at(kPanelFile));
    CHECK(p.refuses(R"([{"op":"extract_dependency","id":"test:ui/textures/panel"},{"op":"set_prop","keys":"nope","prop":"text","value":"x"}])", "op 1 (set_prop)"));
    CHECK(!fs::exists(p.at(kPanelFile)));
    p.run(R"([{"op":"extract_dependency","id":"test:ui/textures/panel"}])");
    CHECK(fs::is_regular_file(p.at(kPanelFile)) && !p.row(kPanel)->embedded());
    CHECK(p.doc->steps().undo() && !fs::exists(p.at(kPanelFile)) && p.row(kPanel)->embedded());
}

void another_file() {
    Project p("relink");
    p.file("Art/panel_v2.png", png('b'));
    p.run(R"([{"op":"add_dependency","path":"UI/test/ui/textures/panel.png"}])");
    p.run(R"([{"op":"relink_dependency","id":"test:ui/textures/panel","path":"Art/panel_v2.png"}])");
    CHECK(p.row(kPanel)->source_hint == "Art/panel_v2.png" && p.row(kPanel)->sha256 == author::Bytes(png('b')).sha256());
}

void graphs_and_machines() {
    Project p("graphs");
    p.run(R"([{"op":"create","type":"Button","id":"resume"},{"op":"put_clip","clip":{"id":"lift","duration":0.2,"tracks":[]}},
        {"op":"put_graph","graph":{"id":"behaviors","nodes":[],"edges":[]}},
        {"op":"put_state_machine","machine":{"id":"button","driver":"interaction","element":"resume","initial":"normal",
         "states":[{"name":"normal"},{"name":"hover","clip":"lift"}],"transitions":[{"to":"hover","blend":0.1}]}}])");
    CHECK(p.doc->archive().graphs.contains("behaviors") && p.doc->archive().state_machines.contains("button"));
    author::write_omui(p.doc->archive());
    CHECK(p.refuses(R"([{"op":"put_graph","graph":{"id":"Bad Id"}}])", "graph.id 'Bad Id' is not a valid graph id"));
    CHECK(p.refuses(R"([{"op":"put_graph","graph":{"id":"g","nodes":5}}])", "Graph 'g': "));
    CHECK(p.refuses(R"([{"op":"remove_graph","id":"none"}])", "No graph 'none'; graphs: [behaviors]"));
    CHECK(p.refuses(R"([{"op":"remove_clip","id":"lift"}])", "'lift' is played by state machine button"));
    p.run(R"([{"op":"remove_graph","id":"behaviors"},{"op":"remove_state_machine","id":"button"}])");
    CHECK(p.doc->archive().graphs.empty() && p.doc->archive().state_machines.empty());
}

void sprite_sheets() {
    Project p("sprites");
    p.run(R"([{"op":"add_dependency","path":"UI/test/ui/textures/panel.png"},
        {"op":"put_sprite_sheet","texture":"test:ui/textures/panel","sprites":[
          {"name":"panel","x":0,"y":0,"w":4,"h":4,"logicalWidth":12,"logicalHeight":12,"slice":{"left":1,"top":1,"right":1,"bottom":1},"edges":"tile","center":"tile","sampling":"nearest"},
          {"name":"dot","x":0,"y":0,"w":2,"h":2},{"name":"dot_hover","x":2,"y":0,"w":2,"h":2}],
         "skins":[{"name":"button","normal":"dot","hover":"dot_hover"}]},
        {"op":"create","type":"Box","id":"bg","style":{"background-image":"test:ui/textures/panel_sprites#panel"}}])");
    const author::Dependency* row = p.row("test:ui/textures/panel_sprites");
    CHECK(row != nullptr && row->kind == ui::DependencyKind::kSprites && row->requires_ids == Strings{kPanel});
    const fs::path file = p.at("UI/test/ui/textures/panel_sprites.sprites.json");
    author::SpriteSheet sheet = read_sheet(file);
    CHECK(sheet.sprites.size() == 3 && sheet.sprites[1].name == "dot_hover" && sheet.width == 4 && sheet.skins.at(0).name == "button");
    CHECK(p.doc->steps().undo_labels().size() == 1);
    author::write_omui(p.doc->archive());

    const Value seen = inspect_sprites(p.doc->archive(), p.context.sources(), {});
    CHECK(seen.at_pointer("/sheets/0/id").as_string() == "test:ui/textures/panel_sprites" && seen.at_pointer("/sheets/0/texture").as_string() == kPanel);
    CHECK(seen.at_pointer("/sheets/0/sprites").array()->size() == 3 && seen.at_pointer("/sheets/0/regionInvalid").is_null());

    p.run(R"([{"op":"put_sprite_sheet","id":"test:ui/textures/panel_sprites","skins":[{"name":"button","normal":"dot"}]}])");
    sheet = read_sheet(file);
    CHECK(sheet.sprites.size() == 3 && !sheet.skins.at(0).hover);
    CHECK(p.doc->steps().undo() && read_sheet(file).skins.at(0).hover == "dot_hover");

    CHECK(p.refuses(R"([{"op":"put_sprite_sheet","texture":"test:ui/textures/panel","skins":[],"sprites":[{"name":"wide","x":2,"y":0,"w":8,"h":2}]}])",
                    "Sprites outside the 4x4 texture 'test:ui/textures/panel': wide"));
    CHECK(p.refuses(R"([{"op":"put_sprite_sheet","texture":"test:ui/textures/panel","sprites":[{"name":"thin","x":0,"y":0,"w":2,"h":2,"slice":{"left":2,"top":0,"right":2,"bottom":0}}],"skins":[]}])", "thin"));
    CHECK(p.refuses(R"([{"op":"put_sprite_sheet","id":"test:ui/textures/nope","sprites":[]}])", "is not a sprite sheet of this document"));
    CHECK(p.refuses(R"([{"op":"put_sprite_sheet","texture":"test:ui/textures/nope","sprites":[]}])", "is not a texture of this document"));
}

void without_a_project() {
    UiDocument doc(make_document(Template::blank_screen, "test:ui/screens/s", "S"), UiDocument::Origin::fresh);
    const auto refuses = [&](std::string_view json, std::string_view why) {
        return !doc.execute(OpBatch::parse_text(json).command({})) && doc.message.contains(why);
    };
    CHECK(refuses(R"([{"op":"add_dependency","path":"a.png"}])", "A path needs an open project (or add the asset by id + kind)"));
    CHECK(refuses(R"([{"op":"embed_dependency","id":"a:b"}])", "This op needs the project's asset sources"));
    CHECK(refuses(R"([{"op":"extract_dependency","id":"a:b"}])", "This op writes into the project: open a project first"));
    CHECK(refuses(R"([{"op":"put_sprite_sheet","texture":"a:b"}])", "Creating a sprite sheet needs an open project"));
}

// A screen that uses a card, which uses a button; both are components of the project.
void components_in_components() {
    Project p("nested");
    const auto save = [&](const char* name) { p.file("UI/test/ui/components/" + std::string(name) + ".omui", author::write_omui(p.doc->archive())); };
    p.show(make_document(Template::button_component, "test:ui/components/btn", "Btn"));
    save("btn");
    p.context.entries(true);
    p.show(make_document(Template::blank_component, "test:ui/components/card", "Card"));
    p.run(R"([{"op":"add_instance","component":"test:ui/components/btn"}])");
    save("card");
    p.context.entries(true);
    p.show(make_document(Template::blank_screen, "test:ui/screens/deck", "Deck"));
    p.run(R"([{"op":"add_instance","component":"test:ui/components/card","as":"c"},{"op":"set_style","keys":"$c/btn/button","style":{"width":222}},
        {"op":"set_prop","keys":"$c/btn/label","prop":"text","value":"Deep"}])");
    CHECK(p.batch->aliases().at("c") == Keys{"card"});
    CHECK(p.row("test:ui/components/btn") != nullptr);
    CHECK(p.row("test:ui/components/card") != nullptr && p.row("test:ui/components/card")->requires_ids == Strings{"test:ui/components/btn"});

    CHECK(p.refuses(R"([{"op":"set_prop","keys":"card/btm/label","prop":"text","value":1}])", "test:ui/components/card has no element 'btm'"));
    CHECK(p.refuses(R"([{"op":"set_prop","keys":"card/btn/lable","prop":"text","value":1}])", "test:ui/components/btn has no element 'lable'"));
    CHECK(p.refuses(R"([{"op":"set_style","keys":"card/root/label","style":{"width":1}}])", "not a nested component instance"));

    const Value label = inspect_element(p.doc->archive(), nullptr, "card/btn/label", false);
    CHECK(label.at_pointer("/override/props/text").as_string() == "Deep" && label["component"].as_string() == "test:ui/components/card");

#ifdef MASON_EDITOR_PAINT
    ScreenOptions options;
    options.sources = p.context.sources();
    Screen screen(p.doc->shared_archive(), options);
    screen.layout({1280, 720, 1, 1});
    const author::Archive& doc = p.doc->archive();
    CHECK(write_json(inspect_tree(doc, &screen, true)).contains("\"card/btn/label\""));
    CHECK(!write_json(inspect_tree(doc, &screen, false)).contains("\"card/btn/label\""));
    const Value button = inspect_element(doc, &screen, "card/btn/button", true);
    CHECK(std::abs(button.at_pointer("/rect/w").as_number(0) - 222) < 0.5);
    CHECK(button.at_pointer("/source/type").as_string() == "Button" && button["type"].as_string() == "Button" && button["name"].as_string() == "button");
    CHECK(button.at_pointer("/computed/width/value").as_integer(0) == 222 && button.at_pointer("/computed/width/from").as_string() == "override");
    CHECK(button.at_pointer("/computed/height/from").as_string() == "inline");
    try {
        inspect_element(doc, &screen, "card/btn/none", false);
        CHECK(false);
    } catch (const std::invalid_argument& e) {
        CHECK(std::string_view(e.what()) == "Component test:ui/components/card has no element 'btn/none' (ui_tree with internals lists them)");
    }

    p.show(make_document(Template::menu_screen, "test:ui/screens/menu", "Menu"));
    Screen menu(p.doc->shared_archive(), options);
    menu.layout({1280, 720, 1, 1});
    const Value title = inspect_element(p.doc->archive(), &menu, "#title", true);
    CHECK(title.at_pointer("/computed/font-size/from").as_string() == "rule test:ui/screens/menu#main#1 .title");
    CHECK(title["matchedRules"].array()->back().as_string().starts_with("test:ui/screens/menu#main#1 .title (spec "));
    CHECK(title.at_pointer("/runtimeClasses/0").as_string() == "title");
    const Value sheets = inspect_sheets(p.doc->archive(), &menu, "title");
    CHECK(sheets["matching"].array()->back()["sheet"].as_string() == "test:ui/screens/menu#main" && sheets["matching"].array()->back()["contributes"].as_bool(false));
#endif
}

}  // namespace

int main() {
    rows();
    files_go_with_the_step();
    another_file();
    graphs_and_machines();
    sprite_sheets();
    without_a_project();
    components_in_components();
    if (failures == 0) std::puts("ok");
    return failures == 0 ? 0 : 1;
}
