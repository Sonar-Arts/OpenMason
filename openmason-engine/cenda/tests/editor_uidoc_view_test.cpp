// How documents are looked at (apps/editor uidoc/view_state.hpp): kept in their files. And a screen made with the
// editor's steps, from nothing to an export and back.

#include "editor_uidoc_files.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/op_batch.hpp"
#include "uidoc/screen.hpp"
#include "uidoc/view_state.hpp"

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::test;

namespace {

void the_view_of_a_document_is_in_its_file() {
    const Folder f;
    Editor e(f);
    std::map<const UiDocument*, DocumentView> views;
    e.documents.stamps = [&](const UiDocument& d) { return view_stamps(d, views[&d]); };
    const UiDocumentPtr d = e.documents.create(Template::menu_screen, "test:ui/screens/a", "A");
    CHECK(e.documents.save_all().empty() && !d->unsaved());

    DocumentView& v = views[d.get()];
    v.frame_width = 1280;
    v.frame_height = 720;
    v.ui_scale = 1.1f;
    v.transform.set(2.0f, 40.4f, -50.5f);
    v.hidden = {"quit", "play"};
    v.locked = {"title"};
    d->select({"quit", "panel"});
    CHECK(!d->unsaved() && e.documents.stamps_changed(*d) && e.documents.save_all().empty() && !e.documents.stamps_changed(*d));
    // To the letter what the Java editor writes, so that neither rewrites what the other saved.
    CHECK(on_disk(d->path()).editor.at("editor/workspace.json").text() ==
          "{\n  \"frame\" : {\n    \"width\" : 1280,\n    \"height\" : 720\n  },\n  \"hidden\" : [ \"play\", \"quit\" ],\n  \"locked\" : [ \"title\" ],\n"
          "  \"pan\" : [ 40.0, -50.0 ],\n  \"pixelRatio\" : 1.0,\n  \"selection\" : [ \"quit\", \"panel\" ],\n  \"uiScale\" : 1.1,\n  \"zoom\" : 2.0\n}");

    Editor other(f);
    const UiDocumentPtr back = other.documents.open(d->path()).document;
    const DocumentView r = restore_view(*back);
    CHECK(r.frame_width == 1280 && r.frame_height == 720 && r.transform.zoom() == 2.0f && r.transform.pan_y() == -50.0f && !r.fit_pending && !r.auto_fit);
    CHECK(r.ui_scale == 1.1f && r.hidden == v.hidden && r.locked == v.locked && back->selection() == (Keys{"quit", "panel"}));
}

void what_is_damaged_is_as_new() {
    author::Archive a = make_document(Template::blank_screen, "test:ui/x", "X");
    const auto view_of = [&](const char* text) {
        a.editor.insert_or_assign("editor/workspace.json", author::Bytes(text));
        UiDocument d(a, UiDocument::Origin::fresh);
        return restore_view(d);
    };
    CHECK(view_of("nothing").frame_width == 1920 && view_of("[]").fit_pending);
    const DocumentView v = view_of(R"({"frame": {"width": 3, "height": "tall"}, "uiScale": 9, "pixelRatio": 0, "zoom": 3, "hidden": [1, "a"], "locked": "b"})");
    CHECK(v.frame_width == 16 && v.frame_height == 1080 && v.ui_scale == 4 && v.pixel_ratio == 0.5f && v.scale() == 2 && v.fit_pending);
    CHECK(v.hidden == Names{"a"} && v.locked.empty());
    CHECK(resolution_of(1280, 800).note == "Steam Deck 16:10" && resolution_of(1, 1).label == "Custom");
}

void a_screen_from_nothing_to_an_export() {
    const Folder f;
    Editor e(f);
    CHECK_EMPTY(e.documents.save(*e.documents.create(Template::button_component, "test:ui/components/big_button", "Big Button")));
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, "test:ui/screens/hud", "HUD");
    const auto run = [&](const uidoc::Command& c) {
        CHECK(d->execute(c));
        CHECK_EMPTY(d->message);
    };
    run(create_node("Box", {"root", "", kLast}));
    const std::string panel = d->primary();
    run(set_style({panel}, "width", ui::Value(400)));
    run(rename_node(panel, "panel"));
    run(add_style_sheet("hud"));
    run(add_rule("hud", "#panel", {{"background-color", "#203040"}}));
    e.project.entries(true);
    run(add_instance("test:ui/components/big_button", e.project.component_rows("test:ui/components/big_button"), {panel, "", kLast}));
    const std::string instance = d->primary();
    CHECK_EMPTY(e.documents.save(*d));
    CHECK(same(d->archive(), on_disk(d->path())));

    const Documents::Exported out = e.documents.export_to(*d, f.path / "hud.sbui", true);
    CHECK_EMPTY(out.error);
    const author::SbuiArchive sbui = author::read_sbui(content_of(out.target), {}).archive;
    CHECK(sbui.assets.size() == 1 && find(*sbui.source.document.root, instance) != nullptr);  // the component travels along
}

// Edits deep inside of nested components are still there in what the game loads, and in a copy opened from that.
void nested_components_travel_along() {
    const Folder f;
    Editor e(f);
    const auto run = [&](UiDocument& d, const char* ops) {
        const OpSources known{[&](const std::string& id) { return e.project.component_rows(id); }, [&](const std::string& id) { return e.project.component_archive(id); }, &e.project};
        return d.execute(OpBatch::parse_text(ops).command(known)) ? std::string() : d.message;
    };
    const auto save = [&](UiDocument& d) {
        CHECK_EMPTY(e.documents.save(d));
        e.project.entries(true);
    };
    save(*e.documents.create(Template::button_component, "test:ui/components/btn", "Btn"));
    const UiDocumentPtr card = e.documents.create(Template::blank_component, "test:ui/components/card", "Card");
    CHECK_EMPTY(run(*card, R"([{"op":"add_instance","component":"test:ui/components/btn"}])"));
    save(*card);
    const UiDocumentPtr deck = e.documents.create(Template::blank_screen, "test:ui/screens/deck", "Deck");
    CHECK_EMPTY(run(*deck, R"([{"op":"add_instance","component":"test:ui/components/card","as":"c"},{"op":"set_style","keys":"$c/btn/button","style":{"width":222}}])"));
    save(*deck);

    const Documents::Exported out = e.documents.export_to(*deck, f.path / "deck.sbui", true);
    CHECK_EMPTY(out.error);
    const auto sbui = std::make_shared<const author::SbuiArchive>(author::read_sbui(content_of(out.target), {}).archive);  // as strict as the game
    CHECK(sbui->assets.size() == 2);
#ifdef MASON_EDITOR_PAINT
    Screen screen(sbui, {});  // no source but the export itself
    screen.layout({1280, 720, 1, 1});
    const Element button = screen.find("card/btn/button");
    CHECK(button && button.rect().width == 222);
#endif

    e.documents.close(deck.get());
    const UiDocumentPtr copy = e.documents.open(out.target).document;
    CHECK(copy && copy->origin() == UiDocument::Origin::sbui_copy);
    if (!copy) return;
    CHECK(run(*copy, R"([{"op":"set_prop","keys":"card/btn/lable","prop":"text","value":1}])").contains("has no element 'lable'"));
    const std::uint64_t before = copy->revision();
    CHECK_EMPTY(run(*copy, R"([{"op":"set_style","keys":"card/btn/button","style":{"width":111}}])"));
    CHECK(copy->revision() > before);
}

}  // namespace

int main() {
    the_view_of_a_document_is_in_its_file();
    what_is_damaged_is_as_new();
    a_screen_from_nothing_to_an_export();
    nested_components_travel_along();
    return failures == 0 ? 0 : 1;
}
