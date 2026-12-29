// "Edit Texture" (OpenMason #208): what a face gets to paint on, and how the texture's history and the model's go together.
#include "editor_mesh_test.hpp"

#include "core/files.hpp"
#include "model/face_texture.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <sstream>

namespace mesh_test {

using namespace paint;

namespace {

constexpr Color kRed = 0xFF0000FFu, kGreen = 0xFF00FF00u;

std::size_t steps(const MeshDocument& d) { return static_cast<const StepHistory&>(d.history()).done(); }
int material_of(const MeshDocument& d, int face) {
    const auto m = mapping_at(d.model(), face);
    return m ? m->map.material_id : 0;
}
const MeshPicture& picture_of(const MeshDocument& d, int face) { return *d.file().pictures.at(material_of(d, face)); }
Color pixel(const MeshPicture& p, int x, int y) { return pixels_of(p.image).at(x, y); }
Color pixel(const MeshDocument& d, int face, int x, int y) { return pixel(picture_of(d, face), x, y); }

void dot(TextureDocument& t, int x, int y, Color c) {
    const auto stroke = std::make_shared<Stroke>(t.layers().active().pixels);
    stroke->record(x, y, t.canvas().at(x, y), c);
    CHECK(t.commit("Pencil", stroke));
}

void give(MeshDocument& d, const std::vector<std::int32_t>& faces, int id, const char* name, const Pixels& picture) {
    d.edit("Give", [&](MeshDocument::Edit& e) {
        MaterialRecord m;
        m.id = id;
        m.name = name;
        m.layer = 2;
        set_material(e, m);
        auto p = std::make_shared<MeshPicture>();
        p->png = write_png(picture);
        CHECK(cenda::omformat::decode_image(std::as_bytes(std::span<const char>(p->png)), p->image));
        e.file().pictures[id] = std::move(p);
        show_material(e, faces, id);
    });
}

void set_auto_resize(MeshDocument& d, int face, bool resizes) {
    d.edit("Auto", [&](MeshDocument::Edit& e) {
        auto m = *mapping_at(e.model(), face);
        m.map.auto_resize = resizes;
        e.check(med_map_faces(e.model(), &m.map, &m.flags, 1));
    });
}

// ---- What "Edit Texture" makes

void own_texture() {
    const auto d = cubes(2);
    const auto t = edit_face_texture(*d, 2);
    const int material = material_of(*d, 2);
    CHECK(steps(*d) == 1 && d->history().undo_label() == "Edit Texture" && material == 101 && material_at(d->model(), material)->name == "Face 2");
    CHECK(t->title() == "Face 2" && t->width() == 16 && t->height() == 16 && t->canvas().at(3, 4) == 0xFFCCCCCCu && !t->unsaved() && !t->history().can_undo());
    CHECK(t->face()->face == 2 && t->face()->material == material && pixel(*d, 2, 3, 4) == 0xFFCCCCCCu);
    CHECK(edit_face_texture(*d, 2)->width() == 16 && steps(*d) == 1);  // it has all it needs
    CHECK(d->history().undo() && material_of(*d, 2) != material && !d->unsaved());

    bool refused = false;
    try {
        edit_face_texture(*d, 99);
    } catch (const std::runtime_error&) { refused = true; }
    CHECK(refused && steps(*d) == 0);
}

void shared_texture() {
    const auto d = cubes(1);
    Pixels picture(16, 16, kRed);
    picture.put(5, 6, kGreen);
    give(*d, {1, 2}, 7, "bricks.omt", picture);
    const std::size_t before = steps(*d);
    const auto t = edit_face_texture(*d, 1);
    CHECK(steps(*d) == before + 1 && material_of(*d, 2) == 7 && material_of(*d, 1) == 101);
    const auto own = material_at(d->model(), 101);
    CHECK(own && own->name == "Face 1" && own->layer == 2 && t->canvas().at(5, 6) == kGreen && t->canvas().at(0, 0) == kRed && picture_of(*d, 1).image.pixels == picture_of(*d, 2).image.pixels);
    // The other one is alone with it now.
    edit_face_texture(*d, 2);
    CHECK(steps(*d) == before + 1 && material_of(*d, 2) == 7);
}

void size_of_the_face() {
    const auto d = cubes(1);
    Pixels picture(8, 4, kRed);
    picture.put(7, 3, kGreen);
    give(*d, {0}, 7, "small.omt", picture);
    set_auto_resize(*d, 0, false);
    std::size_t before = steps(*d);
    CHECK(edit_face_texture(*d, 0)->width() == 8 && steps(*d) == before);
    set_auto_resize(*d, 0, true);
    before = steps(*d);
    const auto t = edit_face_texture(*d, 0);
    CHECK(t->width() == 16 && t->height() == 16 && steps(*d) == before + 1 && material_of(*d, 0) == 7);
    CHECK(t->canvas().at(15, 15) == kGreen && t->canvas().at(13, 15) == kRed && picture_of(*d, 0).image.width == 16);

    // A material that is only a colour has nothing to paint on until somebody does.
    d->edit("Color", [&](MeshDocument::Edit& e) {
        MaterialRecord m;
        m.id = 8, m.name = "Paint", m.base = std::array{1.f, 0.f, 0.f, 1.f};
        set_material(e, m);
        show_material(e, {3}, 8);
    });
    before = steps(*d);
    CHECK(edit_face_texture(*d, 3)->canvas().at(1, 1) == kTransparent && steps(*d) == before && !d->file().pictures.contains(8));
}

// ---- Two histories

struct Open {
    std::shared_ptr<MeshDocument> model = cubes(2);
    std::shared_ptr<TextureDocument> texture;
    PaintedFace face;
    explicit Open(int f) : texture(edit_face_texture(*model, f)), face(model, f, texture) {}
    PaintedFace::Now follow(bool painting = false) { return face.follow(painting); }
};
using Now = PaintedFace::Now;

void painting() {
    Open o(8);
    MeshDocument& m = *o.model;
    const std::size_t opened = steps(m);
    CHECK(o.follow() == Now::same && steps(m) == opened);
    // In the middle of a stroke the model knows nothing of it.
    o.texture->canvas().put(1, 1, kRed);
    CHECK(o.follow(true) == Now::live && o.follow(true) == Now::same && steps(m) == opened && pixel(m, 8, 1, 1) != kRed);
    o.texture->canvas().put(1, 1, 0xFFCCCCCCu);
    CHECK(o.follow() == Now::live && steps(m) == opened);  // given up: the picture is the old one again

    dot(*o.texture, 1, 1, kRed);
    CHECK(o.follow() == Now::same && steps(m) == opened + 1 && m.history().undo_label() == "Paint Face 8" && pixel(m, 8, 1, 1) == kRed && m.unsaved());
    dot(*o.texture, 2, 2, kGreen);
    o.follow();
    CHECK(steps(m) == opened + 1 && pixel(m, 8, 2, 2) == kGreen);
    // What is written has it.
    const MeshDocument again("Again", m.bytes(), counted_ids());
    CHECK(pixel(again, 8, 1, 1) == kRed && pixel(again, 8, 2, 2) == kGreen);

    // Undo in the model: the texture goes back through its own steps, and on again.
    CHECK(m.history().undo() && o.face.behind() && o.follow() == Now::same && !o.face.behind());
    CHECK(o.texture->canvas().at(1, 1) == 0xFFCCCCCCu && !o.texture->history().can_undo() && o.texture->history().can_redo() && steps(m) == opened);
    CHECK(o.follow() == Now::same && m.history().can_redo());  // which is no new step
    CHECK(m.history().redo() && o.follow() == Now::same && o.texture->canvas().at(2, 2) == kGreen && !o.texture->history().can_redo());

    // Undo in the texture: the same step of the model, and taken back with the last stroke.
    CHECK(o.texture->history().undo() && o.follow() == Now::same && pixel(m, 8, 2, 2) != kGreen && pixel(m, 8, 1, 1) == kRed);
    CHECK(o.texture->history().redo() && o.follow() == Now::same && pixel(m, 8, 2, 2) == kGreen);
}

void undone_strokes() {
    Open o(3);
    MeshDocument& m = *o.model;
    const std::size_t opened = steps(m);
    dot(*o.texture, 1, 1, kRed);
    o.follow();
    dot(*o.texture, 2, 1, kRed);
    o.follow();
    CHECK(o.texture->history().undo() && o.follow() == Now::same && steps(m) == opened + 1);
    CHECK(o.texture->history().undo() && o.follow() == Now::same && steps(m) == opened && m.history().undo_label() == "Edit Texture" && pixel(m, 3, 1, 1) == 0xFFCCCCCCu);
    CHECK(o.follow() == Now::same && o.texture->history().redo() && o.follow() == Now::same && steps(m) == opened + 1 && pixel(m, 3, 1, 1) == kRed);

    // A save in between: what was painted after it is a step of its own.
    m.history().mark_saved();
    dot(*o.texture, 3, 1, kGreen);
    o.follow();
    CHECK(steps(m) == opened + 2 && m.history().dirty());
    CHECK(o.texture->history().undo() && o.follow() == Now::same && steps(m) == opened + 1 && !m.history().dirty());
}

void other_pictures() {
    Open o(3);
    MeshDocument& m = *o.model;
    dot(*o.texture, 1, 1, kRed);
    o.follow();
    // Another size is another history.
    CHECK(!o.face.resize(16, 16) && o.face.resize(32, 16) && m.history().undo_label() == "Resize Face Texture");
    CHECK(o.texture->width() == 32 && o.texture->canvas().at(3, 1) == kRed && !o.texture->history().can_undo() && picture_of(m, 3).image.width == 32 && o.follow() == Now::same);
    dot(*o.texture, 0, 0, kGreen);
    o.follow();
    CHECK(m.history().undo() && o.follow() == Now::same && o.texture->width() == 32 && o.texture->canvas().at(0, 0) != kGreen && o.texture->history().can_redo());
    CHECK(m.history().undo() && o.follow() == Now::same && o.texture->width() == 16 && o.texture->canvas().at(1, 1) == kRed && !o.texture->history().can_redo());
    CHECK(o.follow() == Now::same && m.history().can_redo() && m.history().redo() && o.follow() == Now::same && o.texture->width() == 32);

    // What is beside the face in its picture is not seen in the texture; that does not end its history.
    {
        const std::shared_ptr<MeshDocument> d = cubes(1);
        give(*d, {0}, 7, "sheet.omt", Pixels(16, 16, kGreen));
        d->edit("Map", [&](MeshDocument::Edit& e) {
            auto map = *mapping_at(e.model(), 0);
            map.map.u1 = map.map.v1 = 0.5f;
            e.check(med_map_faces(e.model(), &map.map, &map.flags, 1));
            e.check(med_derive(e.model(), e.change()));
        });
        const std::size_t before = steps(*d);
        const auto t = edit_face_texture(*d, 0);
        PaintedFace f(d, 0, t);
        CHECK(steps(*d) == before && t->canvas().at(2, 2) == kGreen && t->canvas().at(12, 12) == kTransparent && f.follow(false) == Now::same);
        dot(*t, 2, 2, kRed);
        f.follow(false);
        CHECK(pixel(*d, 0, 2, 2) == kRed && pixel(*d, 0, 12, 12) == kTransparent);
        CHECK(d->history().undo() && f.follow(false) == Now::same && t->history().can_redo() && t->canvas().at(2, 2) == kGreen && pixel(*d, 0, 12, 12) == kGreen);
        CHECK(d->history().redo() && f.follow(false) == Now::same && t->canvas().at(2, 2) == kRed);
        CHECK(d->history().undo() && f.follow(false) == Now::same && t->history().redo() && f.follow(false) == Now::same);
        CHECK(t->history().undo() && f.follow(false) == Now::same && steps(*d) == before && pixel(*d, 0, 12, 12) == kGreen);
    }

    // A layer's opacity is no step of the texture, so there is no way back through its steps; the picture is right all the same.
    Open p(4);
    p.texture->add_layer("Above");
    dot(*p.texture, 5, 5, kRed);
    p.follow();
    p.model->seal();
    p.texture->set_opacity(1, 0.5f);
    p.follow();
    const Color half = p.texture->layers().composite()->at(5, 5);
    CHECK(half != kRed && pixel(*p.model, 4, 5, 5) == half);
    CHECK(p.model->history().undo() && p.follow() == Now::same && p.texture->layers().composite()->at(5, 5) == kRed);
}

void other_faces() {
    // More faces in a part move the ids of those behind it.
    Open o(8);
    MeshDocument& m = *o.model;
    const std::int32_t first = 0;
    m.edit("Extrude", [&](auto& e) { e.check(med_extrude_faces(e.model(), &first, 1, 0.5f, e.change())); });
    CHECK(o.follow() == Now::same && o.face.face() == 12 && material_of(m, 12) == o.face.material());
    dot(*o.texture, 1, 1, kRed);
    o.follow();
    CHECK(m.history().undo_label() == "Paint Face 12" && pixel(m, 12, 1, 1) == kRed);
    // Two edits, one after the other, are not one step.
    m.edit("Extrude", [&](auto& e) { e.check(med_extrude_faces(e.model(), &first, 1, 0.5f, e.change())); });
    const std::size_t before = steps(m);
    dot(*o.texture, 2, 1, kRed);
    o.follow();
    CHECK(steps(m) == before + 1);

    // Nothing is painted in the middle of a drag of the model; it comes after it.
    m.begin("Drag");
    dot(*o.texture, 3, 1, kRed);
    CHECK(o.follow() == Now::live && m.busy());
    m.cancel();
    o.follow();
    CHECK(pixel(m, o.face.face(), 3, 1) == kRed);

    const std::int32_t face = o.face.face();
    m.edit("Delete", [&](auto& e) { e.check(med_delete_face(e.model(), face, e.change())); });
    CHECK(o.follow() == Now::gone);

    Open cleared(2);
    cleared.model->edit("Clear", [&](MeshDocument::Edit& e) { show_material(e, {2}, 0); });
    CHECK(cleared.follow() == Now::gone);
    Open undone(2);
    CHECK(undone.model->history().undo() && undone.follow() == Now::gone);
    Open closed(2);
    closed.model.reset();
    CHECK(!closed.face.model() && closed.follow() == Now::gone);
}

// ---- What the Java editor recorded (FaceTextureFixtureTest)

template <typename T>
std::string digest(const std::vector<T>& numbers) {
    if (numbers.empty()) return "none";
    std::uint64_t h = 0xcbf29ce484222325u;
    for (const T n : numbers) {
        const auto bits = std::bit_cast<std::uint32_t>(n);
        for (int shift = 0; shift < 32; shift += 8) h = (h ^ (bits >> shift & 0xFF)) * 0x100000001b3u;
    }
    return std::format("{:016x}", h);
}

void as_in_java() {
    const fs::path files = fs::path(MASON_EDITOR_FIXTURES) / "meshes";
    Pixels picture(12, 20);
    std::vector<Color> all(12 * 20);
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = kBlack | static_cast<Color>(i) * 0x010307u;
    picture.replace(all);

    std::istringstream lines(read_file(files / "face-textures.txt").value_or(""));
    std::unique_ptr<MeshDocument> d;
    int faces = 0;
    for (std::string line, model; std::getline(lines, line);) {
        if (line.starts_with("model ")) {
            model = line.substr(6);
            d = std::make_unique<MeshDocument>(files / model, counted_ids());
            continue;
        }
        const std::int32_t face = std::stoi(line);
        const std::int32_t* at = nullptr;
        const float* xyz = nullptr;
        const std::int32_t bound = med_face_outlines(d->model());
        med_floats(d->model(), &xyz);
        med_results(d->model(), &at);
        const std::int32_t corners = at[bound + 1 + face];
        std::vector<float> flat(static_cast<std::size_t>(corners) * 2);
        if (med_flatten_polygon(xyz + at[face], corners, flat.data()) != MED_OK) flat.clear();
        give(*d, {face}, 1000, "Picture", picture);
        const auto t = edit_face_texture(*d, face);
        const std::string mine = std::format("{} {}x{} {} {} {}", face, t->width(), t->height(), digest(flat), digest(face_polygon(d->model(), face)), digest(t->layers().composite()->all()));
        if (mine != line) std::fprintf(stderr, "%s\n  java %s\n  here %s\n", model.c_str(), line.c_str(), mine.c_str());
        CHECK(mine == line);
        ++faces;
    }
    CHECK(faces > 100);
}

}  // namespace

void faces() {
    own_texture();
    shared_texture();
    size_of_the_face();
    painting();
    undone_strokes();
    other_pictures();
    other_faces();
    as_in_java();
}

}  // namespace mesh_test
