// Neighbour shapes (cv_shape_define / cv_block_shape_bind, 2026-12-03): blocks whose model follows their
// neighbours - rounded leaves, walls whose arms join the next post. The contract is in voxel_world.h.
//
// DEFINITION. A shape is compiled once: every mask (2^atoms) gets the distinct models of the rows that hold,
// merged into one Model (quads concatenated, coverage/cull/top recomputed by build_model); masks drawing the same
// models share it, and `cube` marks the masks that draw exactly cube_model. Turned tables (quarter turns about +Y,
// StampRotator.rotateY in cell space) are built from turn 0 when a binding first asks for them; a turned table
// shares one turned model per distinct turn-0 model.
//
// MESHING. resolve_shapes() runs after classify(): for every cell (padding included) of a block with a shape
// binding it evaluates the mask from the padded ids (cells outside the padding read as air) and records the
// cell's model. A CV_BLOCK_CUBE block's shape is detail: in CV_MESH_DETAIL meshes a cell whose mask is not its
// cube leaves the cube rows for `special` (model_at answers its shape model); other meshes keep the cube and only
// learn whether such a cell exists (shape_exposed -> build flag bit2). A non-cube block's shape always applies
// (its id class is special already).
#include "mesh_internal.hpp"
#include "cv_error.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <utility>

namespace cenda::voxel {

namespace {

constexpr int32_t kMaxShapes = CV_SHAPE_MAX_ID + 1;

// The cv_quad face a face points at after one quarter turn (south -> east -> north -> west -> south).
constexpr uint8_t kTurnFace[7] = {0, 1, 5, 4, 2, 3, 6};

std::array<int8_t, 3> turn_offset(const int8_t d[3], int turns) {
    int x = d[0], z = d[2];
    for (int i = 0; i < turns; ++i) {
        const int nx = z, nz = -x;
        x = nx;
        z = nz;
    }
    return {static_cast<int8_t>(x), d[1], static_cast<int8_t>(z)};
}

cv_model_quad turn_quad(cv_model_quad q, int turns) {
    for (int i = 0; i < turns; ++i) {
        for (auto& c : q.pos) {
            const float x = c[0], z = c[2];
            c[0] = z;          // 0.5 + (z - 0.5)
            c[2] = 1.0f - x;   // 0.5 - (x - 0.5)
        }
        const float nx = q.normal[0], nz = q.normal[2];
        q.normal[0] = nz;
        q.normal[2] = -nx;
        q.cull_face = kTurnFace[q.cull_face <= 6 ? q.cull_face : 6];
    }
    return q;
}

// Turn-0 table of a shape: per mask the merged model of its rows (shared between masks with equal row models).
std::shared_ptr<ShapeTurn> compose_turn0(const Shape& sh) {
    auto t = std::make_shared<ShapeTurn>();
    for (size_t a = 0; a < sh.atoms.size(); ++a) {
        t->offsets[a] = {sh.atoms[a].d[0], sh.atoms[a].d[1], sh.atoms[a].d[2]};
    }
    const uint32_t masks = sh.mask_count();
    t->models.resize(masks);
    t->cube.assign(masks, 0);
    std::map<std::vector<int32_t>, std::shared_ptr<const Model>> merged;
    std::vector<int32_t> drawn;
    for (uint32_t mask = 0; mask < masks; ++mask) {
        drawn.clear();
        for (size_t r = 0; r < sh.rows.size(); ++r) {
            const cv_shape_row& row = sh.rows[r];
            if ((mask & row.care) != row.want) continue;
            if (std::find(drawn.begin(), drawn.end(), row.model_id) == drawn.end()) drawn.push_back(row.model_id);
        }
        t->cube[mask] = sh.cube_model >= 0 && drawn.size() == 1 && drawn[0] == sh.cube_model ? 1 : 0;
        auto it = merged.find(drawn);
        if (it == merged.end()) {
            std::vector<cv_model_quad> quads;
            for (int32_t id : drawn) {
                for (size_t r = 0; r < sh.rows.size(); ++r) {
                    if (sh.rows[r].model_id != id) continue;
                    const auto& part = sh.parts[r]->quads;
                    quads.insert(quads.end(), part.begin(), part.end());
                    break;
                }
            }
            it = merged.emplace(drawn, build_model(std::move(quads))).first;
        }
        t->models[mask] = it->second;
    }
    return t;
}

std::shared_ptr<const ShapeTurn> compose_turn(const Shape& sh, int turns) {
    const ShapeTurn& base = *sh.turns[0];
    if (turns == 0) return sh.turns[0];
    auto t = std::make_shared<ShapeTurn>();
    for (size_t a = 0; a < sh.atoms.size(); ++a) t->offsets[a] = turn_offset(sh.atoms[a].d, turns);
    t->cube = base.cube;
    t->models.resize(base.models.size());
    std::map<const Model*, std::shared_ptr<const Model>> turned;
    for (size_t m = 0; m < base.models.size(); ++m) {
        auto it = turned.find(base.models[m].get());
        if (it == turned.end()) it = turned.emplace(base.models[m].get(), turn_model(*base.models[m], turns)).first;
        t->models[m] = it->second;
    }
    return t;
}

// Whether atom a holds for neighbour id nid of a cell holding `self`.
inline bool atom_holds(const ShapeAtom& a, uint16_t nid, uint16_t self, uint16_t air, const uint16_t* flags) {
    switch (a.test) {
        case CV_SHAPE_TEST_CUBE: return nid != air && (flags[nid] & CV_BLOCK_CUBE) != 0;
        case CV_SHAPE_TEST_SAME: return nid == self;
        default: return a.has(nid);
    }
}

bool valid_shape_id(int32_t id) { return id >= 0 && id < kMaxShapes; }

} // namespace

std::shared_ptr<const Model> turn_model(const Model& m, int quarter_turns) {
    const int t = quarter_turns & 3;
    std::vector<cv_model_quad> quads;
    quads.reserve(m.quads.size());
    for (const cv_model_quad& q : m.quads) quads.push_back(turn_quad(q, t));
    return build_model(std::move(quads));
}

void resolve_shapes(MeshWork& w) {
    if (w.any_shaped_cell) std::memset(w.shaped_rows, 0, sizeof w.shaped_rows);
    w.shape_cells.clear();
    w.any_shaped_cell = false;
    w.shape_exposed = false;
    const MeshConfig& cfg = *w.cfg;
    if (cfg.shape_bindings.empty()) return;
    const uint16_t air = world_air(w.world);
    const PaddedCube& p = w.pad;
    for (int py = 0; py < kPad; ++py) {
        for (int pz = 0; pz < kPad; ++pz) {
            const int r = py * kPad + pz;
            if (p.occupancy[r] == 0) continue;
            const uint16_t* row = p.ids + pad_index(0, py, pz);
            const bool interior_row = py >= 1 && py <= 32 && pz >= 1 && pz <= 32;
            for (uint64_t starts = w.id_runs[r]; starts != 0;) {
                const int x0 = std::countr_zero(starts);
                starts &= starts - 1;
                const int x1 = starts != 0 ? std::countr_zero(starts) : kPad;
                const uint16_t id = row[x0];
                if (id == air || !cfg.is_shaped(id)) continue;
                const ShapeBinding* b = cfg.shape_binding(id);
                const bool cube = (w.flags[id] & CV_BLOCK_CUBE) != 0;
                for (int px = x0; px < x1; ++px) {
                    const bool interior = interior_row && px >= 1 && px <= 32;
                    // A detail shape outside detail meshes: only whether the look depends on the mode matters.
                    if (cube && !w.detail && (w.shape_exposed || !interior)) continue;
                    const uint16_t state = b->layer >= 0 ? w.layer_at(b->layer, px, py, pz) : uint16_t{0};
                    const Shape* sh = nullptr;
                    const ShapeTurn* t = cfg.shape_for(id, state, &sh);
                    if (t == nullptr) continue;
                    uint32_t mask = 0;
                    for (size_t a = 0; a < sh->atoms.size(); ++a) {
                        const int nx = px + t->offsets[a][0], ny = py + t->offsets[a][1], nz = pz + t->offsets[a][2];
                        const bool inside = nx >= 0 && nx < kPad && ny >= 0 && ny < kPad && nz >= 0 && nz < kPad;
                        const uint16_t nid = inside ? w.id_at(nx, ny, nz) : air;
                        if (atom_holds(sh->atoms[a], nid, id, air, w.flags)) mask |= 1u << a;
                    }
                    if (cube && t->cube[mask] != 0) continue;   // the plain cube: stays on the cube path
                    if (cube && interior) w.shape_exposed = true;
                    if (cube && !w.detail) continue;
                    const uint64_t bit = uint64_t{1} << px;
                    w.shaped_rows[r] |= bit;
                    w.shape_cells.emplace_back(pad_index(px, py, pz), t->models[mask].get());
                    w.any_shaped_cell = true;
                    if (cube) {
                        w.opaque_cube[r] &= ~bit;
                        w.transp_cube[r] &= ~bit;
                        w.special[r] |= bit;
                    }
                }
            }
        }
    }
}

const Model* shape_model_at(const MeshWork& w, int px, int py, int pz) {
    if (!w.any_shaped_cell || ((w.shaped_rows[py * kPad + pz] >> px) & 1u) == 0) return nullptr;
    const int32_t key = pad_index(px, py, pz);
    auto it = std::lower_bound(w.shape_cells.begin(), w.shape_cells.end(), key,
                               [](const std::pair<int32_t, const Model*>& e, int32_t k) { return e.first < k; });
    return it != w.shape_cells.end() && it->first == key ? it->second : nullptr;
}

} // namespace cenda::voxel

using namespace cenda::voxel;

extern "C" {

int32_t cv_shape_define(cv_world* w, int32_t shape_id, const cv_shape_atom* atoms, int32_t atom_count,
                        const uint16_t* ids, int32_t id_count, const cv_shape_row* rows, int32_t row_count,
                        int32_t cube_model) {
    if (w == nullptr || !valid_shape_id(shape_id) || atom_count < 0 || atom_count > CV_SHAPE_MAX_ATOMS ||
        (atom_count > 0 && atoms == nullptr) || id_count < 0 || (id_count > 0 && ids == nullptr) || row_count < 0 ||
        (row_count > 0 && rows == nullptr) || cube_model >= kMaxModels) {
        cv_set_error("cv_shape_define: bad arguments");
        return CV_ERR_ARG;
    }
    auto sh = std::make_shared<Shape>();
    sh->cube_model = cube_model < 0 ? -1 : cube_model;
    int32_t next_id = 0;
    for (int32_t a = 0; a < atom_count; ++a) {
        const cv_shape_atom& src = atoms[a];
        const bool in_range = src.dx >= -1 && src.dx <= 1 && src.dy >= -1 && src.dy <= 1 && src.dz >= -1 && src.dz <= 1;
        if (!in_range || (src.dx == 0 && src.dy == 0 && src.dz == 0) || src.test > CV_SHAPE_TEST_IDS ||
            (src.test == CV_SHAPE_TEST_IDS) != (src.id_count > 0) || src.id_count < 0 ||
            src.id_count > id_count - next_id) {
            cv_set_error("cv_shape_define: atom %d is malformed", static_cast<int>(a));
            return CV_ERR_ARG;
        }
        ShapeAtom atom;
        atom.d[0] = src.dx;
        atom.d[1] = src.dy;
        atom.d[2] = src.dz;
        atom.test = src.test;
        if (src.test == CV_SHAPE_TEST_IDS) {
            atom.ids.assign(1024, 0);
            for (int32_t i = 0; i < src.id_count; ++i) {
                const uint16_t id = ids[next_id + i];
                atom.ids[id >> 6] |= uint64_t{1} << (id & 63);
            }
            next_id += src.id_count;
        }
        sh->atoms.push_back(std::move(atom));
    }
    if (next_id != id_count) {
        cv_set_error("cv_shape_define: %d ids given, the atoms take %d", static_cast<int>(id_count),
                     static_cast<int>(next_id));
        return CV_ERR_ARG;
    }
    const uint32_t valid_bits = atom_count == 32 ? ~0u : ((1u << atom_count) - 1u);
    for (int32_t r = 0; r < row_count; ++r) {
        const cv_shape_row& row = rows[r];
        if (row.model_id < 0 || row.model_id >= kMaxModels || (row.care & ~valid_bits) != 0 ||
            (row.want & ~row.care) != 0) {
            cv_set_error("cv_shape_define: row %d is malformed", static_cast<int>(r));
            return CV_ERR_ARG;
        }
        sh->rows.push_back(row);
    }
    return mesh_config_edit(w, [&](MeshConfig& c) {
        for (const cv_shape_row& row : sh->rows) {
            const auto m = static_cast<size_t>(row.model_id);
            if (m >= c.models.size() || !c.models[m]) {
                cv_set_error("cv_shape_define: model %d is not defined", static_cast<int>(row.model_id));
                return static_cast<int32_t>(CV_ERR_ARG);
            }
            sh->parts.push_back(c.models[m]);
        }
        sh->turns[0] = compose_turn0(*sh);
        // A redefinition keeps every turn the old shape had (its bindings may use them).
        if (static_cast<size_t>(shape_id) < c.shapes.size() && c.shapes[static_cast<size_t>(shape_id)]) {
            const Shape& old = *c.shapes[static_cast<size_t>(shape_id)];
            for (size_t t = 1; t < 4; ++t) {
                if (old.turns[t]) sh->turns[t] = compose_turn(*sh, static_cast<int>(t));
            }
        }
        if (c.shapes.size() <= static_cast<size_t>(shape_id)) c.shapes.resize(static_cast<size_t>(shape_id) + 1);
        c.shapes[static_cast<size_t>(shape_id)] = sh;
        return static_cast<int32_t>(CV_OK);
    });
}

int32_t cv_block_shape_bind(cv_world* w, uint16_t block_id, int32_t state_layer, uint16_t state_value,
                            int32_t shape_id, int32_t quarter_turns) {
    if (w == nullptr || state_layer >= CV_MAX_LAYERS || shape_id >= kMaxShapes || quarter_turns < 0 ||
        quarter_turns > 3) {
        cv_set_error("cv_block_shape_bind: bad arguments");
        return CV_ERR_ARG;
    }
    return mesh_config_edit(w, [&](MeshConfig& c) {
        if (shape_id >= 0) {
            const auto s = static_cast<size_t>(shape_id);
            if (s >= c.shapes.size() || !c.shapes[s]) {
                cv_set_error("cv_block_shape_bind: shape %d is not defined", static_cast<int>(shape_id));
                return static_cast<int32_t>(CV_ERR_ARG);
            }
            const auto turn = static_cast<size_t>(quarter_turns);
            if (!c.shapes[s]->turns[turn]) {
                auto copy = std::make_shared<Shape>(*c.shapes[s]);
                copy->turns[turn] = compose_turn(*copy, quarter_turns);
                c.shapes[s] = copy;
            }
        }
        const ShapeRef ref{shape_id < 0 ? -1 : shape_id, static_cast<uint8_t>(quarter_turns)};
        ShapeBinding& b = c.shape_bindings[block_id];
        if (state_layer < 0) {
            b.all = ref;
        } else {
            if (b.layer != state_layer) {
                b.layer = state_layer;
                b.by_value.clear();
            }
            if (shape_id < 0) b.by_value.erase(state_value);
            else b.by_value[state_value] = ref;
        }
        if (b.by_value.empty()) b.layer = -1;
        const bool empty = b.all.shape < 0 && b.by_value.empty();
        if (empty) c.shape_bindings.erase(block_id);
        const uint64_t bit = uint64_t{1} << (block_id & 63);
        if (empty) c.shaped[block_id >> 6] &= ~bit;
        else c.shaped[block_id >> 6] |= bit;
        return static_cast<int32_t>(CV_OK);
    });
}

int32_t cv_block_shapes_clear(cv_world* w, int32_t block_id) {
    if (w == nullptr || block_id > 65535) {
        cv_set_error("cv_block_shapes_clear: bad arguments");
        return CV_ERR_ARG;
    }
    return mesh_config_edit(w, [&](MeshConfig& c) {
        if (block_id < 0) {
            c.shape_bindings.clear();
            c.shaped.fill(0);
        } else {
            const auto id = static_cast<uint16_t>(block_id);
            c.shape_bindings.erase(id);
            c.shaped[id >> 6] &= ~(uint64_t{1} << (id & 63));
        }
        return static_cast<int32_t>(CV_OK);
    });
}

int32_t cv_shape_cell(cv_world* w, int64_t x, int64_t y, int64_t z, int32_t* shape_id, int32_t* quarter_turns,
                      int32_t* mask) {
    if (shape_id != nullptr) *shape_id = -1;
    if (quarter_turns != nullptr) *quarter_turns = 0;
    if (mask != nullptr) *mask = 0;
    if (w == nullptr) {
        cv_set_error("cv_shape_cell: null world");
        return CV_ERR_ARG;
    }
    const std::shared_ptr<const MeshConfig> cfg = mesh_config(w);
    const int32_t got = cv_get(w, x, y, z);
    if (got < 0) return got;
    const auto id = static_cast<uint16_t>(got);
    const uint16_t air = world_air(w);
    if (id == air || !cfg->is_shaped(id)) return 0;
    const ShapeBinding* b = cfg->shape_binding(id);
    uint16_t state = 0;
    if (b->layer >= 0) {
        const int32_t v = cv_layer_get(w, b->layer, x, y, z);
        state = v > 0 ? static_cast<uint16_t>(v) : uint16_t{0};
    }
    const ShapeRef ref = cfg->shape_ref(id, state);
    const Shape* sh = nullptr;
    const ShapeTurn* t = cfg->shape_for(id, state, &sh);
    if (t == nullptr) return 0;
    const uint16_t* flags = world_block_flags(w);
    uint32_t m = 0;
    for (size_t a = 0; a < sh->atoms.size(); ++a) {
        const int32_t n = cv_get(w, x + t->offsets[a][0], y + t->offsets[a][1], z + t->offsets[a][2]);
        const uint16_t nid = n >= 0 ? static_cast<uint16_t>(n) : air;
        if (atom_holds(sh->atoms[a], nid, id, air, flags)) m |= 1u << a;
    }
    if (shape_id != nullptr) *shape_id = ref.shape;
    if (quarter_turns != nullptr) *quarter_turns = ref.turns;
    if (mask != nullptr) *mask = static_cast<int32_t>(m);
    const bool cube = (flags[id] & CV_BLOCK_CUBE) != 0;
    return cube && t->cube[m] != 0 ? 0 : 1;
}

int32_t cv_shape_quads(cv_world* w, int32_t shape_id, int32_t quarter_turns, int32_t mask, cv_model_quad* out,
                       int32_t cap) {
    if (w == nullptr || !valid_shape_id(shape_id) || quarter_turns < 0 || quarter_turns > 3 || mask < 0 || cap < 0 ||
        (cap > 0 && out == nullptr)) {
        cv_set_error("cv_shape_quads: bad arguments");
        return CV_ERR_ARG;
    }
    const std::shared_ptr<const MeshConfig> cfg = mesh_config(w);
    const auto s = static_cast<size_t>(shape_id);
    if (s >= cfg->shapes.size() || !cfg->shapes[s]) {
        cv_set_error("cv_shape_quads: shape %d is not defined", static_cast<int>(shape_id));
        return CV_ERR_ARG;
    }
    const Shape& sh = *cfg->shapes[s];
    if (static_cast<uint32_t>(mask) >= sh.mask_count()) {
        cv_set_error("cv_shape_quads: mask %d out of range", static_cast<int>(mask));
        return CV_ERR_ARG;
    }
    // A turn no binding asked for is composed here and dropped (hosts cache what they draw).
    std::shared_ptr<const ShapeTurn> t = sh.turns[static_cast<size_t>(quarter_turns)];
    if (!t) t = compose_turn(sh, quarter_turns);
    const Model& m = *t->models[static_cast<size_t>(mask)];
    const auto n = static_cast<int32_t>(m.quads.size());
    if (n > cap) return static_cast<int32_t>(CV_NEED(n));
    if (n > 0) std::memcpy(out, m.quads.data(), m.quads.size() * sizeof(cv_model_quad));
    return n;
}

} // extern "C"
