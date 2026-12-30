// Open UI documents and their files (apps/editor uidoc/documents.hpp): new, saved, opened again, copies of exports, imports, recovery.

#include "core/value.hpp"
#include "editor_uidoc_files.hpp"

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::test;

namespace {

const fs::path kSamples = fs::path(UI_DOCUMENTS) / "omui";

UiDocument::Stamps workspace(const char* text) { return {{"editor/workspace.json", author::Bytes(text)}}; }

UiDocumentPtr saved_screen(Editor& e, const std::string& id) {
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, id, "S");
    CHECK_EMPTY(e.documents.save(*d));
    return d;
}

void new_ones_go_where_their_id_belongs() {
    const Folder f;
    Editor e(f);
    e.documents.stamps = [](const UiDocument&) { return workspace("{\"zoom\":1}"); };
    const UiDocumentPtr d = e.documents.create(Template::menu_screen, "test:ui/screens/main_menu", "Main Menu");
    CHECK(d->unsaved() && d->path().empty() && d->title() == "Main Menu" && e.documents.active() == d);
    CHECK(d->execute(change_node("title", [](mason::ui::Node& n) { n.props.insert_or_assign("text", "Stonebreak"); })));
    CHECK_EMPTY(e.documents.save(*d));
    const fs::path file = f.path / "project/UI/test/ui/screens/main_menu.omui";
    CHECK(d->path() == normalized(file) && !d->unsaved() && d->message == "Saved UI/test/ui/screens/main_menu.omui");
    CHECK(same(d->archive(), on_disk(file)) && on_disk(file).editor.contains("editor/workspace.json"));

    Editor other(f);
    const UiDocumentPtr again = other.documents.open(file).document;
    CHECK(again && same(again->archive(), d->archive()) && !again->unsaved());
    CHECK(other.documents.open(file).document == again && other.documents.all().size() == 1);

    // Another one with that id does not take its place.
    const UiDocumentPtr twin = other.documents.create(Template::blank_screen, "test:ui/screens/main_menu", "Twin");
    CHECK(other.documents.save(*twin) == "A document already exists at UI/test/ui/screens/main_menu.omui: use Save As" && twin->unsaved());
    std::string error;
    CHECK(twin->save(false, &error) == SaveResult::failed && error.starts_with("A document already exists"));
    CHECK_EMPTY(other.documents.save_as(*twin, f.path / "project/twin"));
    CHECK(twin->path().filename() == "twin.omui" && other.documents.unsaved().empty());

    ProjectContext nowhere([] { return fs::path{}; });
    Documents homeless(nowhere, f.path / "recovery");
    const UiDocumentPtr lost = homeless.create(Template::blank_component, "test:ui/x", "X");
    CHECK(homeless.save(*lost) == "Choose where to save (no project is open)" && lost->save(false, nullptr) == SaveResult::nowhere);
    CHECK(homeless.save_all() == std::vector<std::string>{"X: no location (use Save As)"});
}

void templates_are_whole() {
    for (const TemplateInfo& t : kTemplates) {
        const author::Archive a = make_document(t.id, "test:ui/t", std::string(t.title));
        CHECK(a.manifest.is_component == t.component && a.document.component.has_value() == t.component);
        CHECK(!author::write_omui(a).empty());
    }
    const author::Archive menu = make_document(Template::menu_screen, "test:ui/t", "T");
    CHECK(ids(*menu.document.root) == (Keys{"root", "panel", "title", "play", "play_label", "settings", "settings_label", "quit", "quit_label"}));
    CHECK(names(*menu.document.root) == (Names{"root", "panel", "title", "play", "settings", "quit"}));
}

void exports_open_as_copies() {
    const Folder f;
    Editor e(f);
    const fs::path sbui = f.path / "project/pause_menu.sbui";
    fs::copy_file(kSamples / "pause_menu.sbui", sbui);
    const std::string before = content_of(sbui);
    const UiDocumentPtr copy = e.documents.open(sbui).document;
    CHECK(copy && copy->origin() == UiDocument::Origin::sbui_copy && copy->path().empty() && copy->unsaved());
    if (!copy) return;
    CHECK(copy->archive().dependencies.find("stonebreak:ui/components/stone_button") != nullptr);
    CHECK(e.documents.open(sbui).document == copy && e.documents.all().size() == 1);
    CHECK_EMPTY(e.documents.save(*copy));
    CHECK(content_of(sbui) == before && copy->path().extension() == ".omui");

    const Documents::Opened broken = e.documents.open(f.path / "project/none.omui");
    CHECK(!broken.document && broken.error.starts_with("Cannot open none.omui: "));
}

// What cannot be read says what is wrong with it, wherever that is shown.
void errors_are_told() {
    ui::Findings d;
    d.warning("OTHER", "", "", "Not an error");
    for (const char* pointer : {"", "/a", "/b", "/c", "/d", "/e"}) d.error("INVALID_ID", "x.json", pointer, "No id");
    CHECK(reason(std::runtime_error("It failed")) == "It failed");
    CHECK(reason(ui::FormatError("Cannot read X", d)) == "Cannot read X: ERROR INVALID_ID x.json: No id; ERROR INVALID_ID x.json#/a: No id; ERROR INVALID_ID x.json#/b: No id; "
                                                         "ERROR INVALID_ID x.json#/c: No id; ERROR INVALID_ID x.json#/d: No id; ...");
    CHECK(first_reason(ui::FormatError("Cannot read X", d)) == "Not an error" && first_reason(ui::FormatError("Cannot read X", {})) == "Cannot read X");

    const Folder f;
    Editor e(f);
    for (const char* name : {"broken.omui", "broken.sbui"}) put_file(f.path / "project" / name, "nothing");
    const auto tells = [](const std::string& text, const std::string& start) { return text.starts_with(start) && text.contains(": ERROR ") && !text.ends_with(": "); };
    CHECK(tells(e.documents.open(f.path / "project/broken.omui").error, "Cannot open broken.omui: "));
    CHECK(tells(e.documents.open(f.path / "project/broken.sbui").error, "Cannot open broken.sbui: "));
    CHECK(tells(e.documents.import_into_project(f.path / "project/broken.sbui").error, "Import failed: "));
    const UiDocumentPtr doc = saved_screen(e, "test:ui/screens/e");
    CHECK(!doc->execute({"Read it", [&](Edit&) { author::read_omui("nothing"); }}) && tells(doc->message, "Read it failed: "));
    CHECK(doc->execute(add_node("a")) && e.documents.recovery().write(*doc));
    const Recovery::Slot slot = e.documents.recovery().slots().at(0);
    put_file(slot.archive, "nothing");
    CHECK(!e.documents.restore(*doc, slot) && tells(doc->message, "Cannot restore: ") && fs::exists(slot.archive));
    CHECK(tells(e.documents.open_recovered(slot).error, "Cannot read recovery: "));
}

void exports_become_part_of_the_project() {
    const Folder f;
    Editor e(f);
    const fs::path sbui = f.path / "export.sbui";
    fs::copy_file(kSamples / "pause_menu.sbui", sbui);
    const fs::path target = e.documents.import_target(sbui);
    CHECK(!target.empty() && !fs::exists(target));
    const Documents::Opened first = e.documents.import_into_project(sbui);
    CHECK_EMPTY(first.error);
    CHECK(first.document && first.document->path() == real_path(target) && !first.document->unsaved());
    CHECK(e.documents.import_target(sbui).filename() == "pause_menu_2.omui");

    ProjectContext nowhere([] { return fs::path{}; });
    Documents homeless(nowhere, f.path / "recovery");
    CHECK(homeless.import_into_project(sbui).error == "Import needs an open project" && homeless.import_target(sbui).empty());
}

void what_is_missing_stays_in_the_document() {
    const Folder f;
    Editor e(f);
    const fs::path file = f.path / "project/UI/stonebreak/ui/screens/pause_menu.omui";
    fs::create_directories(file.parent_path());
    fs::copy_file(kSamples / "pause_menu.omui", file);
    const UiDocumentPtr d = e.documents.open(file).document;
    const ArchivePtr original = d->shared_archive();
    CHECK(d->execute(change_node("panel", [](mason::ui::Node& n) { n.style.insert_or_assign("width", 600); })));
    CHECK_EMPTY(e.documents.save(*d));
    const author::Archive back = on_disk(file);
    CHECK(author::write_dependencies(original->dependencies) == author::write_dependencies(back.dependencies));
    CHECK(ids(*original->document.root) == ids(*back.document.root) && original->scripts == back.scripts && original->graphs.size() == back.graphs.size());
}

void a_file_somebody_else_wrote_is_kept() {
    const Folder f;
    Editor e(f);
    const UiDocumentPtr d = saved_screen(e, "test:ui/screens/disk");
    const fs::path file = d->path();
    const std::string theirs = author::write_omui(make_document(Template::menu_screen, "test:ui/screens/other", "O"));
    put_file(file, theirs);
    CHECK(d->execute(add_node("a")));
    CHECK(e.documents.save(*d) == "Not saved: disk.omui changed on disk since it was opened (reopen it to see that version, or Save As over it to replace it)");
    std::string error;
    CHECK(d->save(false, &error) == SaveResult::changed && d->unsaved() && content_of(file) == theirs);
    CHECK_EMPTY(e.documents.save_as(*d, file));
    CHECK(same(d->archive(), on_disk(file)));
    CHECK(d->execute(add_node("b")));
    CHECK_EMPTY(e.documents.save(*d));
    // One that is gone is written again.
    fs::remove_all(file.parent_path());
    CHECK(d->execute(add_node("c")));
    CHECK_EMPTY(e.documents.save(*d));
    CHECK(same(d->archive(), on_disk(file)));

    CHECK(d->execute({"Break", [](Edit& edit) { edit.doc.manifest.document_id = "Not An Id"; }}));
    CHECK(e.documents.save(*d) == "Not saved: Invalid document id 'Not An Id'" && d->unsaved());

    std::error_code ec;
    const fs::path link = f.path / "project/alias.omui";
    fs::create_symlink(file, link, ec);
    if (!ec) CHECK(e.documents.open(link).document == d && e.documents.all().size() == 1);
}

void recovered_work_is_one_step() {
    const Folder f;
    Editor e(f);
    const UiDocumentPtr d = saved_screen(e, "test:ui/screens/r");
    written_long_ago(d->path());
    CHECK(d->execute(add_node("label")) && e.documents.recovery().write(*d));
    CHECK(!e.documents.recovery().newer_than(d->path()));  // its own copy is what is open

    Editor after(f);
    Documents::Opened r = after.documents.open(d->path());
    CHECK(r.document && r.recovery && r.recovery->title == "S" && r.recovery->document_id == "test:ui/screens/r");
    if (!r.recovery) return;
    // Its own copy does not touch what the crash left, and closing it leaves that alone, too.
    CHECK(r.document->execute(add_node("box", "Box")) && after.documents.recovery().write(*r.document));
    after.documents.close(r.document.get());
    CHECK(fs::exists(r.recovery->archive) && find(*on_disk(r.recovery->archive).document.root, "label") != nullptr);

    r = after.documents.open(d->path());
    CHECK(r.recovery && after.documents.restore(*r.document, *r.recovery) && same(r.document->archive(), d->archive()) && r.document->unsaved());
    CHECK(r.document->history().undo() && r.document->root().children.empty() && after.documents.recovery().slots().empty());

    const UiDocumentPtr untitled = after.documents.create(Template::blank_screen, "test:ui/screens/u", "U");
    CHECK(after.documents.recovery().write(*untitled));
    const Recovery::Slot slot = after.documents.recovery().slots().at(0);
    CHECK(slot.file.empty() && after.documents.recovery().is_own(slot));
    const UiDocumentPtr restored = after.documents.open_recovered(slot).document;
    CHECK(restored && restored->origin() == UiDocument::Origin::recovered && restored->unsaved() && restored->path().empty());

    // One that had a file belongs to it again, and may be saved over what is there now.
    CHECK(d->execute(add_node("more")) && e.documents.recovery().release(*d));
    const auto slots = Editor(f).documents.recovery().slots();
    const auto left = std::ranges::find_if(slots, [](const Recovery::Slot& s) { return !s.file.empty(); });
    CHECK(left != slots.end());
    if (left == slots.end()) return;
    Editor third(f);
    const UiDocumentPtr back = third.documents.open_recovered(*left).document;
    CHECK(back && fs::equivalent(back->path(), d->path()) && back->unsaved());
    CHECK_EMPTY(third.documents.save(*back));
    CHECK(find(*on_disk(d->path()).document.root, "more") != nullptr);
}

void copies_come_and_go_with_the_document() {
    const Folder f;
    Editor e(f);
    Recovery& recovery = e.documents.recovery();
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, "test:ui/screens/c", "C");
    e.documents.tick(19);
    CHECK(recovery.slots().empty());
    e.documents.tick(1);
    CHECK(recovery.slots().size() == 1);
    fs::remove(recovery.slots().at(0).meta);
    e.documents.tick(20);
    CHECK(recovery.slots().empty());  // nothing changed since
    CHECK(d->execute(add_node("a")));
    e.documents.tick(20);
    CHECK(recovery.slots().size() == 1);
    CHECK_EMPTY(e.documents.save(*d));
    CHECK(recovery.slots().empty());
    // A copy of its own that is newer than the file is no reason not to save.
    written_long_ago(d->path());
    CHECK(d->execute(add_node("b")) && recovery.write(*d));
    CHECK_EMPTY(e.documents.save(*d));
    CHECK(d->execute(add_node("d")) && recovery.write(*d));
    e.documents.close(d.get());
    CHECK(recovery.slots().empty() && e.documents.all().empty() && !e.documents.active());

    // Dropped, but kept for its author.
    const UiDocumentPtr kept = e.documents.open(d->path()).document;
    written_long_ago(kept->path());
    CHECK(kept->execute(add_node("c")) && e.documents.close_keeping_recovery(kept) && e.documents.all().empty());
    const Documents::Opened again = e.documents.open(kept->path());
    CHECK(again.recovery && e.documents.restore(*again.document, *again.recovery) && same(again.document->archive(), kept->archive()));
}

void recovery_keeps_the_last_state_that_can_be_saved() {
    const Folder f;
    Editor e(f);
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, "test:ui/screens/broken", "B");
    CHECK(d->execute(add_node("a")));
    const ArchivePtr good = d->shared_archive();
    CHECK(d->execute({"Break", [](Edit& edit) { edit.doc.manifest.document_id = "Not An Id"; }}));
    CHECK(e.documents.recovery().write(*d));
    const Recovery::Slot slot = e.documents.recovery().slots().at(0);
    CHECK(same(Recovery::read(slot), *good));
    CHECK(content_of(slot.meta).contains("\"skippedEdits\" : 1") && d->message.starts_with("The document cannot be saved (Invalid document id 'Not An Id')"));
}

void the_view_is_saved_with_the_project() {
    const Folder f;
    Editor e(f);
    std::string zoom = "1";
    std::optional<author::Bytes> timeline = author::Bytes("{\"zoom\":2}");
    e.documents.stamps = [&](const UiDocument&) {
        UiDocument::Stamps out = workspace(zoom.c_str());
        out["editor/timeline.json"] = timeline;
        return out;
    };
    const UiDocumentPtr d = e.documents.create(Template::button_component, "test:ui/components/b", "B");
    CHECK(e.documents.save_all().empty() && !d->unsaved() && !e.documents.stamps_changed(*d));
    written_long_ago(d->path());
    const auto old = fs::last_write_time(d->path());
    CHECK(e.documents.save_all().empty() && fs::last_write_time(d->path()) == old);  // nothing changed, so nothing is written

    zoom = "2";
    CHECK(e.documents.stamps_changed(*d) && !d->unsaved() && e.documents.save_all().empty());
    CHECK(on_disk(d->path()).editor.at("editor/workspace.json").text() == "2" && !e.documents.stamps_changed(*d));

    timeline.reset();  // it went away
    CHECK(e.documents.stamps_changed(*d) && e.documents.save_all().empty() && !on_disk(d->path()).editor.contains("editor/timeline.json"));
}

void exporting() {
    const Folder f;
    Editor e(f);
    const UiDocumentPtr d = saved_screen(e, "test:ui/screens/hud");
    const fs::path target = e.documents.default_export_target(*d);
    CHECK(target == f.path / "project/Exports/UI/hud.sbui");
    const Documents::Exported out = e.documents.export_to(*d, target, true);
    CHECK_EMPTY(out.error);
    CHECK(fs::exists(target) && fs::exists(target.parent_path() / "hud.report.json") && !out.check);  // no game to ask
    CHECK(d->execute(change_node("root", [](mason::ui::Node& n) { n.style.insert_or_assign("background-image", "test:ui/none"); })));
    CHECK(e.documents.export_to(*d, target, true).error.starts_with("Export blocked: "));
}

}  // namespace

int main() {
    new_ones_go_where_their_id_belongs();
    templates_are_whole();
    exports_open_as_copies();
    errors_are_told();
    exports_become_part_of_the_project();
    what_is_missing_stays_in_the_document();
    a_file_somebody_else_wrote_is_kept();
    recovered_work_is_one_step();
    copies_come_and_go_with_the_document();
    recovery_keeps_the_last_state_that_can_be_saved();
    the_view_is_saved_with_the_project();
    exporting();
    return failures == 0 ? 0 : 1;
}
