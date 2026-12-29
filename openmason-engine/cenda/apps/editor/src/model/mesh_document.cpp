#include "model/mesh_document.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor {

namespace {

std::string text(const char* s) { return s ? s : ""; }

[[noreturn]] void refused() {
    const std::string why = med_last_error();
    throw std::runtime_error(why.empty() ? "the engine refused it" : why);
}

std::int64_t bakes_of(const med_model* m) {
    std::int64_t bakes = 0;
    med_parts_state(m, nullptr, nullptr, &bakes);
    return bakes;
}

// What of the materials a picture shows.
std::vector<std::array<float, 8>> looks(const med_model* m) {
    std::vector<std::array<float, 8>> out;
    for (std::int32_t i = 0; i < med_material_count(m); ++i) {
        med_material x{};
        if (med_material_at(m, i, &x) != MED_OK) continue;
        out.push_back({static_cast<float>(x.id), static_cast<float>(x.layer), static_cast<float>(x.has_base), static_cast<float>(x.emissive), x.base[0], x.base[1],
                       x.base[2], x.base[3]});
    }
    return out;
}

}  // namespace

// ---- The state -----------------------------------------------------------------------------------------------------------------

int MeshState::part(std::string_view id) const {
    const auto it = std::ranges::find(parts, id, &Part::id);
    return it == parts.end() ? -1 : static_cast<int>(it - parts.begin());
}

int MeshState::part_of_face(int face) const {
    const auto it = std::ranges::find_if(parts, [&](const Part& p) { return face >= p.face_start && face < p.face_start + p.face_count; });
    return it == parts.end() ? -1 : static_cast<int>(it - parts.begin());
}

namespace {

template <typename T>
int place_of(const std::vector<T>& list, std::string_view key, std::string T::*field) {
    const auto it = std::ranges::find_if(list, [&](const T& x) { return x.*field == key; });
    return it == list.end() ? -1 : static_cast<int>(it - list.begin());
}

// Each group of three numbers of a record, one after the other.
template <std::size_t N>
std::array<float, N> threes(const float* const (&from)[N / 3]) {
    std::array<float, N> out{};
    for (std::size_t k = 0; k < N / 3; ++k) std::copy_n(from[k], 3, out.begin() + static_cast<std::ptrdiff_t>(k * 3));
    return out;
}

void read_rig(const med_model* m, MeshState& s) {
    for (std::int32_t i = 0; i < med_bone_count(m); ++i) {
        co_bone b{};
        if (med_bone_at(m, i, &b) != MED_OK) refused();
        s.bones.push_back({text(b.id), text(b.name), text(b.parent_bone_id), threes<12>({b.origin, b.pos, b.rot, b.endpoint})});
    }
    for (std::int32_t i = 0; i < med_socket_count(m); ++i) {
        co_attachment a{};
        if (med_socket_at(m, i, &a) != MED_OK) refused();
        s.sockets.push_back({text(a.id), text(a.name), text(a.parent_part_id), text(a.parent_part_name), threes<9>({a.pos, a.rot, a.scale})});
    }
    for (std::int32_t i = 0; i < med_key_count(m); ++i) {
        med_key k{};
        if (med_key_at(m, i, &k) != MED_OK) refused();
        s.keys.push_back({text(k.name), k.value, k.low, k.high, k.rows, k.parts});
    }
    for (std::int32_t i = 0; i < med_group_count(m); ++i) {
        med_group g{};
        if (med_group_at(m, i, &g) != MED_OK) refused();
        s.groups.push_back({text(g.name), g.rows});
    }
}

}  // namespace

int MeshState::bone(std::string_view id) const { return place_of(bones, id, &Bone::id); }
int MeshState::socket(std::string_view id) const { return place_of(sockets, id, &Socket::id); }
int MeshState::key(std::string_view name) const { return place_of(keys, name, &Key::name); }
int MeshState::group(std::string_view name) const { return place_of(groups, name, &Group::name); }

std::shared_ptr<const MeshState> MeshDocument::state() const {
    if (state_ && state_revision_ == revision_) return state_;
    auto s = std::make_shared<MeshState>();
    for (std::int32_t i = 0; i < med_part_count(model()); ++i) {
        med_part p{};
        med_geometry g{};
        if (med_part_at(model(), i, &p) != MED_OK || med_part_geometry(model(), i, &g) != MED_OK) refused();
        MeshState::Part part{text(p.id), text(p.name), text(p.parent), p.visible != 0, p.locked != 0, {}, p.face_start, p.face_count, g.vertex_count, g.index_count / 3,
                             std::max(0, med_weighted_vertices(model(), i))};
        part.placed = threes<12>({p.origin, p.position, p.rotation, p.scale});
        s->parts.push_back(std::move(part));
    }
    read_rig(model(), *s);
    for (std::int32_t i = 0; i < med_material_count(model()); ++i) {
        med_material m{};
        if (med_material_at(model(), i, &m) != MED_OK || m.id == 0) continue;
        MeshState::Material out{m.id, text(m.name), m.layer, file_.pictures.contains(m.id), std::nullopt};
        if (m.has_base) out.color = std::to_array(m.base);
        s->materials.push_back(std::move(out));
    }
    co_mesh_info info{};
    if (mesh_ && co_mesh_info_get(mesh_.get(), &info) == CO_OK) {
        s->faces = info.face_count;
        s->triangles = info.triangle_count;
        s->edges = info.edge_count;
        // An edit may leave vertices that nothing uses any more.
        const auto corners = derived<std::int32_t>(CO_MESH_A_VERTEX_CORNER_OFFSETS);
        for (std::size_t v = 1; v < corners.size(); ++v) s->vertices += corners[v] > corners[v - 1];
    }
    state_ = std::move(s);
    state_revision_ = revision_;
    return state_;
}

// ---- Opening, writing ------------------------------------------------------------------------------------------------------------

MeshDocument::MeshDocument(const fs::path& file, NewId new_id) : Document(to_utf8(file.stem())), new_id_(std::move(new_id)) {
    read_ = read(file);
    open(read_);
}

MeshDocument::MeshDocument(std::string name, std::string_view omo, NewId new_id) : Document(std::move(name)), new_id_(std::move(new_id)) { open(omo); }

void MeshDocument::open(std::string_view omo) {
    file_ = read_mesh(omo, new_id_);
    mesh_.reset(med_derived(model()));
    opened_ = keep();
    changes_ = {MED_DERIVED | MED_STRUCTURE | MED_TRIANGLES | MED_TEXTURES | MED_NORMALS, {}, true};
}

std::string MeshDocument::bytes() const {
    if (busy()) throw std::runtime_error("something is being changed");
    if (!read_.empty() && opened_.same_as(keep())) return read_;
    std::string written = write_mesh(file_);
    // For hidden parts the mesh was derived anew, twice: the same one, but the engine moves only its own from now on.
    if (Handle<co_mesh, co_mesh_destroy> now(med_derived(model())); now != mesh_) {
        mesh_ = std::move(now);
        changes_.flags |= MED_DERIVED | MED_STRUCTURE | MED_TRIANGLES | MED_NORMALS;
    }
    return written;
}

// ---- Undo --------------------------------------------------------------------------------------------------------------------------

bool MeshDocument::Kept::same_as(const Kept& o) const {
    return name == o.name && placed == o.placed && own_texture == o.own_texture && pictures == o.pictures && med_same_snapshot(model.get(), o.model.get()) == 1;
}

MeshDocument::Kept MeshDocument::keep() const {
    std::shared_ptr<med_snapshot> model(med_capture(file_.model.get()), med_snapshot_destroy);
    if (!model) refused();
    return {std::move(model), file_.pictures, file_.own_texture, file_.name, file_.placed, numbering_};
}

void MeshDocument::go_back(const Kept& to) {
    if (open_) {  // somebody undid in the middle of a drag: that goes first
        open_.reset();
        close_holds();
    }
    med_change change{};
    if (med_restore(model(), to.model.get(), nullptr, &change) != MED_OK) refused();
    changes_.pictures = true;
    file_.pictures = to.pictures;
    file_.own_texture = to.own_texture;
    file_.name = to.name;
    file_.placed = to.placed;
    changed(change);
    numbering_ = to.numbering;
}

bool MeshDocument::push(const std::string& label, const std::string& merge_key, const Kept& before) {
    const Kept after = keep();
    if (before.same_as(after)) return false;
    steps().push({label, [this, before] { go_back(before); }, [this, after] { go_back(after); }, merge_key});
    return true;
}

// ---- Edits -------------------------------------------------------------------------------------------------------------------------

med_change* MeshDocument::Edit::change() {
    changes_.push_back(std::make_unique<med_change>());
    return changes_.back().get();
}

std::int32_t MeshDocument::Edit::check(std::int32_t result) const {
    if (result < MED_NONE) refused();
    return result;
}

void MeshDocument::changed(const med_change& c) {
    changes_.flags |= c.flags;
    if (c.flags & MED_DERIVED) {
        mesh_.reset(med_derived(model()));
        changes_.moved.clear();  // everything is new
    }
    for (std::int32_t i = 0; i < c.span_count; ++i) changes_.moved.push_back({c.spans[i * 2], c.spans[i * 2 + 1]});
    ++revision_;
}

void MeshDocument::close_holds() {
    std::int32_t holds = 0;
    for (med_parts_state(model(), &holds, nullptr, nullptr); holds > 0; --holds) {
        med_change change{};
        med_parts_release(model(), &change);
        changed(change);
    }
}

void MeshDocument::go_on(const What& what) {
    const std::int64_t bakes = bakes_of(model());
    const auto pictures = file_.pictures;
    const auto own = file_.own_texture;
    const auto materials = looks(model());
    Edit e(*this);
    const auto tell = [&] {
        for (const auto& c : e.changes_) changed(*c);
        ++revision_;  // names and locks change without a word
        if (bakes_of(model()) != bakes) numbering_ = ++last_numbering_;
        changes_.pictures = changes_.pictures || file_.pictures != pictures || file_.own_texture != own || looks(model()) != materials;
    };
    try {
        what(e);
    } catch (...) {
        tell();
        throw;
    }
    tell();
}

bool MeshDocument::edit(const std::string& label, const What& what, const std::string& merge_key) {
    if (busy()) throw std::runtime_error("something is being changed");
    const Kept before = keep();
    try {
        go_on(what);
    } catch (...) {
        close_holds();
        go_back(before);
        throw;
    }
    return push(label, merge_key, before);
}

void MeshDocument::begin(const std::string& label) {
    if (busy()) throw std::runtime_error("something is being changed");
    open_ = Open{label, keep()};
}

bool MeshDocument::end(const std::string& label) {
    if (!open_) return false;
    const Open done = *std::exchange(open_, std::nullopt);
    close_holds();
    return push(label.empty() ? done.label : label, {}, done.before);
}

void MeshDocument::cancel() {
    if (!open_) return;
    const Kept before = std::exchange(open_, std::nullopt)->before;
    close_holds();
    go_back(before);
}

}  // namespace mason::editor
