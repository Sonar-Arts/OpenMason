// The assets of UI documents (apps/editor uidoc/): the files of a project, images and sprite sheets, textures in a game's own container,
// and the rows a component brings along.

#include "asset_edits.hpp"
#include "core/value.hpp"
#include "editor_uidoc_files.hpp"
#include "json.hpp"
#include "omformat/zip_archive.hpp"
#include "paint/texture_document.hpp"
#include "uidoc/document_commands.hpp"
#include "uidoc/images.hpp"
#include "uidoc/sheet_draft.hpp"

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::test;
using ui::DependencyKind;

namespace {

constexpr const char* kTexture = "UI/test/ui/textures/bands.omt";
constexpr const char* kSheet = "UI/test/ui/sprites/bands.sprites.json";
constexpr const char* kSheetId = "test:ui/sprites/bands";

// 6 x 3 pixels of the Texture Editor, one of them painted so that no two are the same.
std::string texture(std::uint8_t shade) {
    paint::TextureDocument t("bands", 6, 3);
    t.canvas().put(0, 0, paint::pack(shade, 0, 0, 255));
    return t.bytes();
}

author::SheetSprite sprite(const std::string& name, int x) {
    author::SheetSprite s;
    s.name = name;
    s.x = x;
    s.w = 2;
    s.h = 3;
    return s;
}

author::SpriteSheet bands() {
    author::SpriteSheet s;
    s.texture = "test:ui/textures/bands";
    s.width = 6;
    s.height = 3;
    s.sprites = {sprite("left", 0), sprite("middle", 2), sprite("right", 4)};
    author::SheetSkin k;
    k.name = "button";
    k.normal = "left";
    k.hover = "middle";
    k.disabled = "right";
    s.skins = {k};
    return s;
}

std::string text_of(const author::SpriteSheet& s) { return author::write_json(author::write_sprites(s)); }

// A game with textures in files of its own: ".tcx", which say who they are.
Game game() {
    Game g;
    g.textures = {{"test.tcx", ".tcx", "texture.omt", "manifest.json", "/checksum", "/createdAt"}};
    return g;
}

std::string container(const std::string& omt) {
    const auto entry = [](const char* name, const std::string& text) {
        const std::span bytes = std::as_bytes(std::span(text));
        return cenda::omformat::ZipEntry{name, {bytes.begin(), bytes.end()}, false};
    };
    const auto out = cenda::omformat::write_zip(
        {entry("manifest.json", R"({"textureId":"test:bands","author":"somebody","checksum":"","createdAt":"2026-01-01T00:00:00Z","omtFile":"texture.omt"})"), entry("texture.omt", omt)});
    return {reinterpret_cast<const char*>(out.data()), out.size()};
}

std::string manifest_in(const std::string& file) {
    for (const auto& entry : cenda::omformat::read_zip(std::as_bytes(std::span(file)))) {
        if (entry.name == "manifest.json") return {reinterpret_cast<const char*>(entry.data.data()), entry.data.size()};
    }
    return {};
}

// A project with the texture and its sheet, and a screen that uses them.
struct Screen {
    explicit Screen(const Folder& f, const Game* g = nullptr) : editor(f, g), root(f.path / "project") {
        put_file(root / kTexture, texture(1));
        put_file(root / kSheet, text_of(bands()));
        doc = editor.documents.create(Template::blank_screen, "test:ui/screens/s", "S");
        for (const ProjectImage& i : project_images(editor.project)) {
            if (i.relative == kSheet) CHECK(doc->execute(add_sheet(editor.project, i)));
        }
    }
    Editor editor;
    fs::path root;
    UiDocumentPtr doc;
};

void files_get_ids_and_sheets_bring_their_texture() {
    const Folder f;
    Screen s(f);
    put_file(s.root / "Textures/loose icon.omt", texture(2));
    put_file(s.root / from_utf8("Textures/..Ha\u00e4 & Co..png"), "picture");
    put_file(s.root / "target/skipped.png", "picture");
    put_file(s.root / ".hidden/skipped.png", "picture");
    const std::vector<ProjectImage> images = project_images(s.editor.project);
    CHECK(images.size() == 4);
    if (images.size() != 4) return;
    CHECK(images[0].id == "project:textures/_ha____co_" && images[0].kind == DependencyKind::kImage);
    CHECK(images[1].relative == "Textures/loose icon.omt" && images[1].id == "project:textures/loose_icon" && images[1].kind == DependencyKind::kTexture);
    CHECK(images[2].id == kSheetId && images[2].kind == DependencyKind::kSprites && images[3].id == "test:ui/textures/bands");

    const author::Archive& a = s.doc->archive();
    const author::Dependency* row = a.dependencies.find(kSheetId);
    CHECK(row && row->requires_ids == std::vector<std::string>{"test:ui/textures/bands"} && row->source_hint == kSheet);
    CHECK(a.dependencies.find("test:ui/textures/bands") != nullptr);
    std::vector<std::string> refs;
    for (const ImageChoice& c : image_choices(a, s.editor.project.sources())) refs.push_back(c.ref + (c.skin ? " (skin)" : ""));
    CHECK(refs == (std::vector<std::string>{"test:ui/textures/bands", "test:ui/sprites/bands#left", "test:ui/sprites/bands#middle", "test:ui/sprites/bands#right",
                                            "test:ui/sprites/bands#button (skin)"}));

    author::SpriteSheet lost = bands();
    lost.texture = "test:ui/textures/none";
    put_file(s.root / "UI/test/lost.sprites.json", text_of(lost));
    CHECK(!s.doc->execute(add_sheet(s.editor.project, {s.root / "UI/test/lost.sprites.json", "UI/test/lost.sprites.json", DependencyKind::kSprites, "test:lost"})));
    CHECK(s.doc->message == "Sprite sheet UI/test/lost.sprites.json draws from 'test:ui/textures/none', which is neither listed by this document nor found in the project");
}

void sheet_edits_are_steps_that_write_the_file() {
    const Folder f;
    Screen s(f);
    const std::string original = content_of(s.root / kSheet);
    SheetDraft draft(kSheetId, bands());
    author::SheetSprite left = *draft.sheet().sprite("left");
    left.slice = {1, 1, 0, 1};
    draft.set_sprite("left", left);
    CHECK(draft.rename("left", "frame") && draft.sheet().skin("button")->normal == "frame");
    CHECK(s.doc->execute(save_sheet(kSheetId, draft.sheet(), s.editor.project)));
    const std::string written = content_of(s.root / kSheet);
    CHECK(written == text_of(draft.sheet()) && text_of(read_sheet(s.root / kSheet)) == written);
    CHECK(s.doc->archive().dependencies.find(kSheetId)->sha256 == author::Bytes(written).sha256());
    CHECK(s.doc->history().undo() && content_of(s.root / kSheet) == original);
    CHECK(s.doc->history().redo() && content_of(s.root / kSheet) == written);

    CHECK(s.doc->execute(asset_edit(author::embed(s.doc->archive(), kSheetId, s.editor.project.sources(), {}))));
    CHECK(s.doc->execute(save_sheet(kSheetId, bands(), s.editor.project)) && content_of(s.root / kSheet) == written);
    CHECK(s.doc->archive().assets.at(*s.doc->archive().dependencies.find(kSheetId)->entry).text() == original);
    CHECK(!s.doc->execute(save_sheet("test:none", bands(), s.editor.project)) && s.doc->message == "'test:none' is not a sprite sheet of this document");
}

void new_sheets() {
    const Folder f;
    Screen s(f);
    const std::string id = "test:ui/textures/bands_sprites";
    CHECK(s.doc->execute(new_sheet(s.doc->archive(), s.editor.project, "test:ui/textures/bands")));
    const author::SpriteSheet made = read_sheet(s.root / "UI/test/ui/textures/bands_sprites.sprites.json");
    CHECK(made.width == 6 && made.height == 3 && made.sprites.empty() && s.doc->archive().dependencies.find(id)->requires_ids.at(0) == "test:ui/textures/bands");
    const auto refused = [&](const std::string& texture) {
        try {
            new_sheet(s.doc->archive(), s.editor.project, texture);
        } catch (const Refused& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK(refused(kSheetId) == "'test:ui/sprites/bands' is not a texture of this document");
    put_file(s.root / kTexture, "nothing");
    CHECK(refused("test:ui/textures/bands") == "Texture 'test:ui/textures/bands' does not resolve to a readable texture");
}

void editing_a_texture() {
    const Folder f;
    Screen s(f);
    const auto of = [&](const std::string& ref) { return editable_texture(s.doc->archive(), ref, s.editor.project); };
    CHECK(of("test:ui/sprites/bands#middle").file == s.root / kTexture && !of("test:ui/textures/bands").container);
    CHECK(of("none").problem == "No texture selected" && of("").problem == "No texture selected");
    CHECK(of("test:x").problem == "'test:x' is not a texture of this document");
    fs::remove(s.root / kTexture);
    CHECK(of("test:ui/textures/bands").problem == "'test:ui/textures/bands' does not resolve");
    put_file(s.root / "UI/test/flat.png", "picture");
    CHECK(s.doc->execute(add_image(s.editor.project, {s.root / "UI/test/flat.png", "UI/test/flat.png", DependencyKind::kImage, "test:flat"})));
    CHECK(of("test:flat").problem.starts_with("'test:flat' is a flat PNG; "));
    put_file(s.root / kTexture, texture(1));
    CHECK(s.doc->execute(asset_edit(author::embed(s.doc->archive(), "test:ui/textures/bands", s.editor.project.sources(), {}))));
    CHECK(of("test:ui/textures/bands").problem == "'test:ui/textures/bands' is an embedded snapshot; extract it to the project (UI Assets) to edit the shared texture");
}

void a_games_container_is_edited_through_its_layers() {
    const Folder f;
    const Game g = game();
    Editor e(f, &g);
    const fs::path tcx = f.path / "project/UI/test/ui/textures/bands.tcx", omt = f.path / "project/UI/test/ui/textures/bands.omt";
    put_file(tcx, container(texture(1)));
    const UiDocumentPtr d = e.documents.create(Template::blank_screen, "test:ui/screens/s", "S");
    const std::vector<ProjectImage> images = project_images(e.project);
    CHECK(images.size() == 1 && images[0].id == "test:ui/textures/bands");
    CHECK(d->execute(add_image(e.project, images.at(0))));
    CHECK(d->execute(new_sheet(d->archive(), e.project, images.at(0).id)));  // it has a size
    const EditableTexture t = editable_texture(d->archive(), images.at(0).id, e.project);
    CHECK(t.ok() && t.container);

    TextureLinks links;
    fs::path opened;
    CHECK_EMPTY(links.edit(t, [&](const fs::path& file) { return opened = file, std::string(); }, g.textures));
    CHECK(opened == omt && content_of(omt) == texture(1));
    CHECK(links.edit(t, nullptr, g.textures) == "The Texture Editor is not available");

    put_file(omt, texture(2));
    CHECK(links.saved(omt, g.textures) == (std::vector<fs::path>{omt, tcx}));
    CHECK(unwrap_texture(g.textures[0], content_of(tcx)) == texture(2) && plain_texture(content_of(tcx), g.textures) == texture(2));
    const Value fields = parse_json(manifest_in(content_of(tcx))).value_or(Value());
    CHECK(fields["textureId"].as_string() == "test:bands" && fields["checksum"].as_string() == author::Bytes(texture(2)).sha256());
    CHECK(fields["createdAt"].as_string() > "2026-01-01T00:00:00Z" && fields["createdAt"].as_string().ends_with('Z'));

    // After a restart the file beside it is enough. Files that are none of a game's stay alone.
    CHECK(TextureLinks().container_for(omt, g.textures) == tcx && TextureLinks().saved(f.path / "x.omt", g.textures).size() == 1);

    // The container is newer (somebody pulled): what lies beside it is stale, and kept.
    put_file(tcx, container(texture(3)));
    written_long_ago(omt);
    CHECK(content_of(omt_source_for(tcx, g.textures)) == texture(3) && content_of(omt.parent_path() / "bands.omt.stale") == texture(2));
    // One that is newer than its container is its author's.
    put_file(omt, texture(4));
    written_long_ago(tcx);
    CHECK(content_of(omt_source_for(tcx, g.textures)) == texture(4));

    put_file(tcx, "nothing");
    CHECK(links.edit(t, [](const fs::path&) { return std::string(); }, g.textures) == "Cannot open the layered source of bands.tcx: bands.tcx is not a readable texture container");
}

// One Stonebreak ships: put together again it is the same but for the time.
void a_shipped_container_stays_what_it_was() {
    const TextureContainer c{"stonebreak.sbt", ".sbt", "texture.omt", "manifest.json", "/checksum", "/createdAt"};
    const std::string file = content_of(fs::path(MASON_GAME_FIXTURES) / "ui/shared/stonebreak/ui/hud/heart_full.sbt");
    const std::string omt = unwrap_texture(c, file).value_or("");
    const auto size = author::texture_size(file, texture_sizes({c}));
    CHECK(size && size->width > 0);
    const auto again = rewrap_texture(c, file, omt);
    CHECK(again && unwrap_texture(c, *again) == omt);
    if (!again) return;
    Value before = parse_json(manifest_in(file)).value_or(Value()), after = parse_json(manifest_in(*again)).value_or(Value());
    CHECK(!before["checksum"].is_null() && before != after);
    before.set("createdAt", after["createdAt"]);
    CHECK(write_json(before) == write_json(after));  // the order of its fields, too
}

void sheet_drafts() {
    SheetDraft d("s", bands());
    const author::SheetSprite left = *d.sheet().sprite("left");
    author::SheetSprite moved = left;
    moved.w = 1;
    d.set_sprite("left", moved, "drag");
    moved.h = 2;
    d.set_sprite("left", moved, "drag");
    d.end_interaction();
    CHECK(d.dirty());
    d.undo();
    CHECK(!d.dirty() && !d.can_undo() && d.sheet().sprite("left")->w == 2);
    d.redo();
    CHECK(d.sheet().sprite("left")->h == 2 && d.can_undo() && !d.can_redo());
    d.mark_applied();
    CHECK(!d.dirty());

    d.select("right");
    d.remove("right");
    CHECK(d.selected().empty() && !d.sheet().skin("button")->disabled);
    d.remove("left");
    CHECK(d.sheet().skin("button") == nullptr);
    CHECK(!d.rename("middle", "9bad") && d.fresh_name("middle") == "middle_2" && d.fresh_name("middle_7") == "middle_2" && d.fresh_name("free_7") == "free");
    CHECK(d.add_sprite(9, 9, 0, 0) == "sprite" && d.selected_sprite()->w == 1 && d.sheet().sprites.front().name == "middle");
    CHECK(d.add_skin("sprite") == "skin" && d.rename("sprite", "box") && d.selected_skin()->normal == "box" && d.rename("skin", "a") && d.selected() == "a");
    d.duplicate("a");
    CHECK(d.selected() == "a_2" && d.sheet().skins.size() == 2);
    CHECK(d.check(6, 3).regions == std::vector<std::string>{"box"});
    d.accept_texture_size(12, 12);
    CHECK(d.sheet().width == 12 && d.check(12, 12).findings.list.empty());
    d.reload(bands());
    CHECK(!d.dirty() && !d.can_undo() && d.selected().empty());
}

author::Dependency shared(const std::string& id, DependencyKind kind) {
    author::Dependency r;
    r.id = id;
    r.kind = kind;
    r.sha256 = author::Bytes(id).sha256();
    return r;
}

void a_component_brings_what_is_nested_in_it() {
    const Folder f;
    Editor e(f);
    const auto component = [&](const std::string& id, const std::vector<author::Dependency>& rows, const std::string& uses) {
        const UiDocumentPtr d = e.documents.create(Template::blank_component, id, id);
        CHECK(d->execute({"Uses", [&](Edit& edit) {
                              for (const author::Dependency& r : rows) ensure(edit, r);
                              if (uses.empty()) return;
                              auto use = std::make_shared<ui::Node>(*make_node("use", "Instance"));
                              use->instance.emplace().component = uses;
                              edit.set_root(insert(edit.root(), {"root", "", kLast}, use));
                          }}));
        CHECK_EMPTY(e.documents.save(*d));
        e.project.entries(true);
    };
    component("test:ui/btn", {shared("test:ui/art", DependencyKind::kTexture)}, "");
    component("test:ui/card", {shared("test:ui/btn", DependencyKind::kComponent)}, "test:ui/btn");
    e.project.entries(true);
    const std::vector<author::Dependency> rows = e.project.component_rows("test:ui/card");
    CHECK(rows.size() == 3);
    if (rows.size() != 3) return;
    CHECK(rows[0].id == "test:ui/card" && rows[0].requires_ids == (std::vector<std::string>{"test:ui/art", "test:ui/btn"}) && rows[0].source_hint == "UI/test/ui/card.omui");
    CHECK(rows[1].id == "test:ui/art" && rows[2].id == "test:ui/btn" && rows[2].requires_ids == std::vector<std::string>{"test:ui/art"});
    CHECK(rows[2].sha256 == author::Bytes(content_of(f.path / "project/UI/test/ui/btn.omui")).sha256());  // of now, not what the card says
    CHECK(e.project.component_rows("test:ui/none").empty() && e.project.component_archive("test:ui/btn") != nullptr);
}

void what_lies_in_a_project() {
    const Folder f;
    Editor e(f);
    const fs::path ui = f.path / "project/UI";
    put_file(ui / "test/ui/themes/stone.uss.json", "{}");
    put_file(ui / "test/ui/scripts/b.lua", "");
    put_file(ui / "loose.lua", "");
    put_file(ui / "test/broken.omui", "nothing");
    put_file(f.path / "project/top.sbui", "nothing");
    put_file(f.path / "project/top.lua", "");
    CHECK_EMPTY(e.documents.save(*e.documents.create(Template::blank_component, "test:ui/z", "Zebra")));
    CHECK_EMPTY(e.documents.save(*e.documents.create(Template::blank_component, "test:ui/y", "")));
    CHECK_EMPTY(e.documents.save(*e.documents.create(Template::blank_screen, "test:ui/s", "Screen")));
    std::string all;
    for (const ProjectContext::Entry& i : e.project.entries(true)) all += i.label() + " [" + i.document_id + "] " + i.relative + "\n";
    CHECK(all == "Screen [test:ui/s] UI/test/ui/s.omui\n"
                 "y.omui [test:ui/y] UI/test/ui/y.omui\nZebra [test:ui/z] UI/test/ui/z.omui\n"
                 "top.sbui [] top.sbui\n"
                 "stone.uss.json [test:ui/themes/stone] UI/test/ui/themes/stone.uss.json\n"
                 "b.lua [test:ui/scripts/b] UI/test/ui/scripts/b.lua\nloose.lua [] UI/loose.lua\n"
                 "broken.omui [] UI/test/broken.omui\n");
    CHECK(e.project.components().size() == 2 && e.project.relative(f.path / "elsewhere") == "" && e.project.relative(ui / "a/../b") == "UI/b");
    CHECK(e.project.convention_path("test:ui/a/b") == f.path / "project/UI/test/ui/a/b.omui");
}

}  // namespace

int main() {
    files_get_ids_and_sheets_bring_their_texture();
    sheet_edits_are_steps_that_write_the_file();
    new_sheets();
    editing_a_texture();
    a_games_container_is_edited_through_its_layers();
    a_shipped_container_stays_what_it_was();
    sheet_drafts();
    a_component_brings_what_is_nested_in_it();
    what_lies_in_a_project();
    return failures == 0 ? 0 : 1;
}
