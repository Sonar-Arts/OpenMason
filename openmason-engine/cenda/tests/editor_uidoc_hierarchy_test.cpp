// The lists of the UI workspace without its windows (apps/editor uidoc/palette.hpp, uidoc/hierarchy.hpp): what a document can be made of, and the
// rows of its tree with the slots and insides of components.

#include "editor_uidoc_files.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/hierarchy.hpp"
#include "uidoc/override_commands.hpp"
#include "uidoc/palette.hpp"

#include <algorithm>

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::test;

namespace {

using Row = HierarchyRow;
using Kind = Row::Kind;

const std::string kCard = "test:ui/components/card_view";

// A component of the project with a slot, a screen that uses it, and what the screen has in it: root [menu [play, quit], card {body: [line]}].
struct Screens {
    explicit Screens(const Folder& f) : editor(f) {
        const UiDocumentPtr card = editor.documents.create(Template::blank_component, kCard, "Card View");
        CHECK(card->execute(add_node("frame", "Box")) && card->execute(add_node("heading", "Label", "frame")) && card->execute(set_component_slot("body", "frame")));
        CHECK_EMPTY(editor.documents.save(*card));
        doc = editor.documents.create(Template::blank_screen, "test:ui/screens/start", "Start");
        CHECK(doc->execute(add_node("menu", "Box")) && doc->execute(add_node("play", "Button", "menu")) && doc->execute(add_node("quit", "Button", "menu")));
        CHECK(doc->execute(place_palette_item("component:" + kCard, editor.project, end_of("root"))));
        card_id = doc->primary();
        CHECK(doc->execute({"Fill", [this](Edit& e) { e.set_root(insert(e.root(), {card_id, "body", kLast}, make_node("line", "Label"))); }}));
        editor.project.entries(true);
    }
    std::vector<Row> rows(std::string_view query = {}, Screen* screen = nullptr) const { return hierarchy(*doc, view, screen, query); }

    Editor editor;
    UiDocumentPtr doc;
    std::string card_id;
    DocumentView view;
};

Keys keys_of(const std::vector<Row>& rows) {
    Keys out;
    for (const Row& r : rows) out.push_back(r.key);
    return out;
}
const Row& row(const std::vector<Row>& rows, const std::string& key) {
    const auto at = std::ranges::find(rows, key, &Row::key);
    CHECK(at != rows.end());
    static const Row kNone{.kind = Kind::node, .key = {}, .type = {}, .label = {}, .detail = {}};
    return at != rows.end() ? *at : kNone;
}

void palette_lists_what_there_is() {
    const Folder f;
    Screens s(f);
    const std::vector<PaletteSection> all = palette(s.doc.get(), s.editor.project);
    CHECK(all.size() == 4 && all[0].name == "Layout" && all[1].name == "Common" && all[2].name == "Game" && all[3].name == "Components");
    CHECK(all[0].items.size() == 3 && all[0].items[1].label == "ScrollView" && all[0].items[1].feature == "ui-scroll" && all[0].items[0].feature.empty());
    CHECK(all[1].items.size() == 4 && all[2].items.size() == 2 && all[2].items[0].label == "DrawProvider");
    // In the table of the document, else of the project; a document does not offer itself.
    CHECK(all[3].items.size() == 1 && all[3].items[0].label == "Card View" && all[3].items[0].description == kCard + " (shared)" && all[3].items[0].type == "Instance");
    const std::vector<PaletteSection> none = palette(nullptr, s.editor.project);
    CHECK(none[3].items.size() == 1 && none[3].items[0].description == kCard + " (project: UI/test/ui/components/card_view.omui)");
    const UiDocumentPtr card = s.editor.documents.open(s.editor.project.convention_path(kCard)).document;
    CHECK(card && palette(card.get(), s.editor.project)[3].items.empty());

    CHECK(matches(all[3].items[0], "card") && matches(all[3].items[0], "(shared)") && matches(all[0].items[0], "") && !matches(all[0].items[0], "zzz"));

    set_game_widgets({{.type = "demo:ItemSlot", .description = "A slot"}, {.type = "demo:Map", .description = "A map"}}, {{"ItemSlot", "demo:ItemSlot"}});
    const std::vector<PaletteItem> game = palette(nullptr, s.editor.project)[2].items;
    CHECK(game.size() == 4 && game[0].payload == "widget:ItemSlot" && game[1].payload == "widget:demo:Map" && game[1].description == "A map");  // the old name where there is one
    set_game_widgets({});
}

void palette_places_things() {
    const Folder f;
    Screens s(f);
    CHECK(s.doc->execute(place_palette_item("widget:Label", s.editor.project, child_at("menu", 1))));
    const std::string label = s.doc->primary();
    CHECK(locate(s.doc->root(), label) == (Place{"menu", "", 1}) && find(s.doc->root(), label)->type == "Label");
    CHECK(s.doc->archive().dependencies.find(kCard) != nullptr && find(s.doc->root(), s.card_id)->instance->component == kCard);

    // A component of the project that cannot be read any more is refused with the reason.
    put_file(s.editor.project.convention_path(kCard), "broken, and longer than nothing");
    CHECK(!s.doc->execute(place_palette_item("component:" + kCard, s.editor.project, end_of("root"))) && s.doc->message.starts_with("Cannot add " + kCard + ": "));
}

void rows_follow_the_tree() {
    const Folder f;
    Screens s(f);
    const std::string slot = s.card_id + "#slot:body";
    std::vector<Row> rows = s.rows();
    CHECK(keys_of(rows) == (Keys{"root", "menu", "play", "quit", s.card_id, slot, "line"}));
    CHECK(row(rows, "menu").expandable && row(rows, "menu").expanded && !row(rows, "play").expandable && row(rows, "play").depth == 2 && row(rows, "line").depth == 3);
    CHECK(row(rows, slot).kind == Kind::slot && row(rows, slot).instance == s.card_id && row(rows, slot).slot == "body" && row(rows, s.card_id).detail == "card_view");
    s.view.collapsed = {"menu", s.card_id};
    rows = s.rows();
    CHECK(keys_of(rows) == (Keys{"root", "menu", s.card_id}) && row(rows, "menu").expandable && !row(rows, "menu").expanded);

    // A name in place of the id, and the beginning of a text.
    CHECK(s.doc->execute(rename_node("line", "headline")) && s.doc->execute(set_prop({"line"}, "text", "Eighteen letters, and more")) && s.doc->execute(set_classes("quit", {"danger"})));
    rows = s.rows("line");  // flat, what is folded too
    CHECK(keys_of(rows) == (Keys{"line"}) && rows[0].depth == 0 && rows[0].label == "headline" && rows[0].detail == "Label  \"Eighteen letters, ...\"");
    CHECK(keys_of(s.rows("danger")) == (Keys{"quit"}) && keys_of(s.rows("button")) == (Keys{"play", "quit"}) && keys_of(s.rows("card_v")).size() == 1 && s.rows("zzz").empty());

    // What is chosen shows.
    s.doc->select({"play"});
    reveal_selection(*s.doc, s.view);
    CHECK(!s.view.collapsed.contains("menu") && s.view.collapsed.contains(s.card_id));
    s.doc->select({s.card_id + "/heading"});
    reveal_selection(*s.doc, s.view);
    CHECK(s.view.collapsed.empty() && s.view.show_internals.contains(s.card_id));
}

void insides_of_components_show() {
    const Folder f;
    Screens s(f);
    std::unique_ptr<Screen> screen;
    try {
        screen = std::make_unique<Screen>(s.doc->shared_archive(), ScreenOptions{.sources = s.editor.project.sources()});
    } catch (const std::runtime_error& e) {
        std::printf("no screen here: %s\n", e.what());
        return;
    }
    // The slot is known from the component, whether or not something is in it.
    CHECK(s.doc->execute(delete_nodes({"line"})));
    screen->reload(s.doc->shared_archive());
    CHECK(keys_of(s.rows({}, screen.get())) == (Keys{"root", "menu", "play", "quit", s.card_id, s.card_id + "#slot:body"}));
    s.view.show_internals = {s.card_id};
    const std::vector<Row> rows = s.rows({}, screen.get());
    const std::string heading = s.card_id + "/heading";
    CHECK(row(rows, heading).kind == Kind::inner && row(rows, heading).label == "heading" && row(rows, heading).instance == s.card_id && !row(rows, heading).expandable);
    CHECK(row(rows, heading).depth == row(rows, s.card_id + "/frame").depth + 1);
    CHECK(!is_overridden(*s.doc, heading) && s.doc->execute(override_prop(heading, "text", "Changed")) && is_overridden(*s.doc, heading) && !is_overridden(*s.doc, "menu"));

    CHECK(troubled_elements(screen.get()).empty() && troubled_elements(nullptr).empty());
    using Severity = mason::ui::Diagnostic::Severity;
    screen->report({Severity::kWarning, "INVALID_VALUE", "play", "a"});
    screen->report({Severity::kError, "INVALID_VALUE", "play", "b"});
    screen->report({Severity::kInfo, "INVALID_VALUE", "quit", "c"});
    const auto troubled = troubled_elements(screen.get());
    CHECK(troubled.size() == 1 && troubled.at("play") == Severity::kError);
}

void ranges_and_drops() {
    const Folder f;
    Screens s(f);
    const std::vector<Row> rows = s.rows();
    CHECK(row_range(rows, "play", s.card_id) == (Keys{"play", "quit", s.card_id}) && row_range(rows, "line", "quit") == (Keys{"quit", s.card_id, "line"}));
    CHECK(row_range(rows, "play", "play") == (Keys{"play"}));

    const auto drop = [&](const std::string& key, float at) { return drop_place(*s.doc, row(rows, key), at); };
    CHECK(drop("menu", 0.1f) == child_at("root", 0) && drop("menu", 0.5f) == end_of("menu") && drop("menu", 0.9f) == child_at("root", 1));
    CHECK(drop("root", 0.1f) == end_of("root") && drop("root", 0.9f) == end_of("root"));
    CHECK(drop("line", 0.4f) == (Place{s.card_id, "body", 0}) && drop("line", 0.6f) == (Place{s.card_id, "body", 1}));  // a label holds nothing
    CHECK(drop(s.card_id, 0.6f) == child_at("root", 2) && drop(s.card_id + "#slot:body", 0.1f) == (Place{s.card_id, "body", kLast}));
    Row gone = row(rows, "menu");
    gone.key = "gone";
    CHECK(!drop_place(*s.doc, gone, 0.5f));
}

}  // namespace

int main() {
    palette_lists_what_there_is();
    palette_places_things();
    rows_follow_the_tree();
    insides_of_components_show();
    ranges_and_drops();
    if (failures > 0) std::fprintf(stderr, "%d checks failed\n", failures);
    return failures > 0 ? 1 : 0;
}
