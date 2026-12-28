#include "shading.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mason::edit {
namespace {

using cenda::model::jfloat_equals;

template <typename T>
void check_result(T result) {
    if (result < 0) throw Refused(MED_ERR_ARG, co_last_error());
}

bool same_floats(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!jfloat_equals(a[i], b[i])) return false;
    }
    return true;
}

std::vector<uint32_t> read_smooth(const co_shading* store) {
    const uint32_t* words = nullptr;
    const int64_t count = co_shading_smooth_words(store, &words);
    check_result(count);
    if (count <= 0) return {};
    return {words, words + static_cast<size_t>(count)};
}

int64_t sharp_count(const co_shading* store) {
    const int64_t count = co_shading_sharp_edges(store, nullptr, 0);
    check_result(count);
    return count;
}

std::vector<float> read_sharp(const co_shading* store) {
    const int64_t count = sharp_count(store);
    if (count <= 0) return {};
    std::vector<float> out(static_cast<size_t>(count) * 6);
    const int64_t got = co_shading_sharp_edges(store, out.data(), count);
    check_result(got);
    out.resize(static_cast<size_t>(std::min(count, got)) * 6);
    return out;
}

int64_t custom_normal_count(const co_shading* store) {
    const int64_t count = co_shading_custom_normals(store, nullptr, nullptr, nullptr, 0);
    check_result(count);
    return count;
}

struct CustomNormal {
    int32_t face;
    float x, y, z;
    int16_t oct_x, oct_y;
};

std::vector<CustomNormal> read_custom(const co_shading* store) {
    const int64_t count = custom_normal_count(store);
    if (count <= 0) return {};
    std::vector<int32_t> faces(static_cast<size_t>(count));
    std::vector<float> positions(static_cast<size_t>(count) * 3);
    std::vector<int16_t> oct(static_cast<size_t>(count) * 2);
    const int64_t got = co_shading_custom_normals(store, faces.data(), positions.data(), oct.data(), count);
    check_result(got);
    const size_t kept = static_cast<size_t>(std::min(count, got));
    std::vector<CustomNormal> out;
    out.reserve(kept);
    for (size_t i = 0; i < kept; ++i) {
        out.push_back({faces[i], positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2], oct[i * 2],
                       oct[i * 2 + 1]});
    }
    return out;
}

bool store_empty(const co_shading* store) {
    const std::vector<uint32_t> smooth = read_smooth(store);
    for (const uint32_t word : smooth) {
        if (word != 0) return false;
    }
    if (sharp_count(store) != 0) return false;
    if (custom_normal_count(store) != 0) return false;
    return co_shading_auto_smooth(store) == 0.0f;
}

bool content_equal(const co_shading* a, const co_shading* b) {
    if (a == b) return true;
    if (a == nullptr || b == nullptr) return false;

    const std::vector<uint32_t> a_smooth = read_smooth(a);
    const std::vector<uint32_t> b_smooth = read_smooth(b);
    if (a_smooth != b_smooth) return false;

    const float a_auto = co_shading_auto_smooth(a);
    const float b_auto = co_shading_auto_smooth(b);
    if (!jfloat_equals(a_auto, b_auto)) return false;

    const std::vector<float> a_sharp = read_sharp(a);
    const std::vector<float> b_sharp = read_sharp(b);
    if (!same_floats(a_sharp, b_sharp)) return false;

    const std::vector<CustomNormal> a_custom = read_custom(a);
    const std::vector<CustomNormal> b_custom = read_custom(b);
    if (a_custom.size() != b_custom.size()) return false;
    for (size_t i = 0; i < a_custom.size(); ++i) {
        const CustomNormal& x = a_custom[i];
        const CustomNormal& y = b_custom[i];
        if (x.face != y.face || x.oct_x != y.oct_x || x.oct_y != y.oct_y || !jfloat_equals(x.x, y.x) ||
            !jfloat_equals(x.y, y.y) || !jfloat_equals(x.z, y.z)) {
            return false;
        }
    }
    return true;
}

bool same_span(const Shading::Span& a, const Shading::Span& b) {
    return a.part == b.part && a.face_start == b.face_start && a.face_count == b.face_count;
}

std::vector<Shading::Span> sorted_spans(const std::vector<Shading::Span>& spans) {
    std::vector<Shading::Span> out = spans;
    std::stable_sort(out.begin(), out.end(), [](const Shading::Span& a, const Shading::Span& b) {
        return a.face_start < b.face_start;
    });
    return out;
}

// The last positive-count span at a start wins; a zero-count span only wins when it is the first eligible one.
const Shading::Span* owner(const std::vector<Shading::Span>& sorted, int32_t face) {
    const Shading::Span* best = nullptr;
    for (const Shading::Span& span : sorted) {
        if (span.face_start > face) break;
        if (best == nullptr || span.face_start > best->face_start || span.face_count > 0) best = &span;
    }
    return best;
}

int32_t java_sub(int32_t a, int32_t b) {
    return std::bit_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
}

uint32_t java_float_bits(float f) {
    return std::isnan(f) ? 0x7fc00000u : cenda::model::float_bits(f);
}

uint64_t moved_key(const float* p) {
    auto word = [p](size_t i) {
        const int32_t bits = std::bit_cast<int32_t>(java_float_bits(p[i]));
        return static_cast<uint64_t>(static_cast<int64_t>(bits));
    };
    const uint64_t thirty_one = static_cast<uint64_t>(31);
    return (word(0) * thirty_one + word(1)) * thirty_one + word(2);
}

template <typename Baseline, typename Slice>
void move_changed(co_shading* store, const Baseline& base, const Slice& slice) {
    const std::vector<float>& now = slice.positions;
    const std::vector<float>& was = base.positions;
    if (same_floats(now, was)) return;

    std::vector<float> old_positions;
    std::vector<float> new_positions;
    old_positions.reserve(now.size());
    new_positions.reserve(now.size());
    std::set<uint64_t> seen;
    for (size_t c = 0; c < now.size() / 3; ++c) {
        const size_t o = c * 3;
        if (now[o] == was[o] && now[o + 1] == was[o + 1] && now[o + 2] == was[o + 2]) continue;
        const uint64_t key = moved_key(was.data() + o);
        if (!seen.insert(key).second) continue;
        old_positions.insert(old_positions.end(), was.data() + o, was.data() + o + 3);
        new_positions.insert(new_positions.end(), now.data() + o, now.data() + o + 3);
    }
    if (!old_positions.empty()) {
        check_result(co_shading_move_vertices(store, old_positions.data(), new_positions.data(),
                                              static_cast<int64_t>(old_positions.size() / 3)));
    }
}

template <typename Slice>
std::vector<int32_t> distinct_faces(const Slice& slice) {
    std::vector<int32_t> out = slice.triangle_faces;
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

template <typename Slice>
std::vector<uint8_t> custom_corners(const Slice& slice, const co_shading* store) {
    const float eps = co_shading_weld_epsilon(store);
    const float eps_sq = eps * eps;
    const std::vector<CustomNormal> normals = read_custom(store);
    std::map<int32_t, std::vector<const CustomNormal*>> by_face;
    for (const CustomNormal& normal : normals) by_face[normal.face].push_back(&normal);

    std::vector<uint8_t> out(slice.corners.size(), 0);
    const std::vector<float>& p = slice.positions;
    for (size_t c = 0; c < out.size(); ++c) {
        const auto found = by_face.find(slice.corner_faces[c]);
        if (found == by_face.end()) continue;
        for (const CustomNormal* normal : found->second) {
            const float dx = p[c * 3] - normal->x;
            const float dy = p[c * 3 + 1] - normal->y;
            const float dz = p[c * 3 + 2] - normal->z;
            if (dx * dx + dy * dy + dz * dz < eps_sq) {
                out[c] = 1;
                break;
            }
        }
    }
    return out;
}

template <typename Slice, typename Cache>
const std::vector<int16_t>* normals_of(const Slice& slice, co_shading* store, Cache& cache) {
    const auto found = cache.find(slice.key);
    const uint64_t revision = co_shading_revision(store);
    if (found != cache.end() && found->second.store == store && found->second.revision == revision &&
        same_floats(found->second.positions, slice.positions) && found->second.indices == slice.indices &&
        found->second.triangle_faces == slice.triangle_faces) {
        return &found->second.oct;
    }

    const int64_t vertices = static_cast<int64_t>(slice.positions.size() / 3);
    std::vector<float> xyz(static_cast<size_t>(std::max<int64_t>(1, vertices * 3)));
    std::vector<int16_t> oct(static_cast<size_t>(std::max<int64_t>(1, vertices * 2)));
    const float* positions = slice.positions.empty() ? nullptr : slice.positions.data();
    const int32_t* indices = slice.indices.empty() ? nullptr : slice.indices.data();
    const int32_t* faces = slice.triangle_faces.empty() ? nullptr : slice.triangle_faces.data();
    check_result(co_shading_compute(store, positions, vertices, indices, static_cast<int64_t>(slice.indices.size()),
                                    faces, xyz.data(), oct.data()));

    auto& entry = cache[slice.key];
    entry.store = store;
    entry.revision = revision;
    entry.positions = slice.positions;
    entry.indices = slice.indices;
    entry.triangle_faces = slice.triangle_faces;
    entry.oct = std::move(oct);
    return &entry.oct;
}

std::shared_ptr<const co_shading> keep_clone(co_shading* raw) {
    if (raw == nullptr) throw std::bad_alloc();
    return {raw, [](const co_shading* store) { co_shading_destroy(const_cast<co_shading*>(store)); }};
}

struct PartData {
    co_part part{};
    std::string key;

    co_part* native_part() {
        part.id = key.c_str();
        return &part;
    }
};

std::vector<PartData> document_parts(const co_doc* doc) {
    const int32_t count = co_doc_parts_get(doc, nullptr, 0);
    check_result(count);
    if (count <= 0) return {};
    std::vector<co_part> raw(static_cast<size_t>(count));
    const int32_t got = co_doc_parts_get(doc, raw.data(), count);
    check_result(got);
    const size_t kept = static_cast<size_t>(std::min(count, got));
    std::vector<PartData> out;
    out.reserve(kept);
    for (size_t i = 0; i < kept; ++i) {
        PartData part;
        part.part = raw[i];
        part.key = raw[i].id != nullptr ? raw[i].id : "";
        // The shading calls use only ranges. Copy the key because a document write invalidates borrowed strings.
        part.part.id = nullptr;
        part.part.name = nullptr;
        part.part.parent_id = nullptr;
        part.part.bone_id = nullptr;
        out.push_back(std::move(part));
    }
    return out;
}

bool document_shading_empty(const co_doc* doc) {
    const uint32_t* words = nullptr;
    const int64_t smooth_count = co_doc_shading_smooth(doc, &words);
    check_result(smooth_count);
    for (int64_t i = 0; i < smooth_count; ++i) {
        if (words[static_cast<size_t>(i)] != 0) return false;
    }
    const int64_t sharp = co_doc_shading_sharp_edges(doc, nullptr);
    check_result(sharp);
    if (sharp != 0) return false;
    float degrees = 0.0f;
    const int32_t has_auto = co_doc_shading_auto_smooth(doc, &degrees);
    check_result(has_auto);
    if (has_auto != 0) return false;
    const int64_t custom = co_doc_shading_custom_normals(doc, nullptr, nullptr);
    check_result(custom);
    return custom == 0;
}

}  // namespace

bool Shading::any() const {
    for (const auto& entry : stores_) {
        if (!store_empty(entry.second.get())) return true;
    }
    return false;
}

void Shading::sync(const View& now) {
    last_spans_ = now.spans;
    if (stores_.empty()) {
        baselines_.clear();
        return;
    }
    if (now.mesh == nullptr) return;

    const std::vector<Slice> slices = slice(now);
    for (const Slice& current : slices) {
        if (current.corners.empty()) continue;  // a hidden part keeps its old baseline
        co_shading* store = find(current.key);
        const auto base = baselines_.find(current.key);
        if (store != nullptr && base != baselines_.end()) {
            if (base->second.corner_faces == current.corner_faces) {
                move_changed(store, base->second, current);
            } else {
                std::array<int64_t, 3> dropped{};
                const float* positions = current.positions.empty() ? nullptr : current.positions.data();
                const int32_t* indices = current.indices.empty() ? nullptr : current.indices.data();
                const int32_t* faces = current.triangle_faces.empty() ? nullptr : current.triangle_faces.data();
                check_result(co_shading_reconcile(store, positions, static_cast<int64_t>(current.positions.size() / 3),
                                                  indices, static_cast<int64_t>(current.indices.size()), faces,
                                                  dropped.data()));
            }
        }
        baselines_.insert_or_assign(current.key, Baseline{current.corner_faces, current.positions});
    }
}

void Shading::sync_outgoing(const co_mesh* mesh) {
    const View outgoing{mesh, last_spans_};
    sync(outgoing);
}

void Shading::adopt(const View& now) {
    last_spans_ = now.spans;
    if (stores_.empty() || now.mesh == nullptr) return;
    for (const Slice& current : slice(now)) {
        if (!current.corners.empty()) {
            baselines_.insert_or_assign(current.key, Baseline{current.corner_faces, current.positions});
        }
    }
}

void Shading::clear() {
    for (auto& entry : stores_) entry.second.reset();
    stores_.clear();
    baselines_.clear();
    normals_.clear();
}

void Shading::set_smooth(const View& now, std::span<const int32_t> faces, bool smooth) {
    sync(now);
    for (const auto& [key, local] : own_faces(now, faces)) {
        if (!smooth && find(key) == nullptr) continue;
        co_shading* store = open(key, now);
        check_result(co_shading_set_smooth(store, local.data(), static_cast<int64_t>(local.size()), smooth ? 1 : 0));
    }
}

void Shading::set_auto_smooth(const View& now, const Keys* keys, const std::vector<int32_t>* faces, float degrees) {
    std::vector<int32_t> all_faces;
    const std::vector<int32_t>* selected = faces;
    if (selected == nullptr) {
        all_faces = faces_of(now, keys);
        selected = &all_faces;
    }
    const std::span<const int32_t> face_span(selected->data(), selected->size());
    set_smooth(now, face_span, true);

    std::vector<std::string> touched;
    auto add = [&touched](const std::string& key) {
        if (std::find(touched.begin(), touched.end(), key) == touched.end()) touched.push_back(key);
    };
    for (const auto& [key, local] : own_faces(now, face_span)) {
        (void)local;
        add(key);
    }
    if (keys != nullptr) {
        for (const std::string& key : *keys) add(key);
    }
    for (const std::string& key : touched) {
        co_shading* store = open(key, now);
        check_result(co_shading_set_auto_smooth(store, degrees));
    }
}

void Shading::mark_sharp(const View& now, const Keys* keys, std::span<const float> edges, bool sharp) {
    if (edges.size() < 6) return;
    sync(now);
    const size_t count = edges.size() / 6;
    std::vector<uint32_t> pairs(count * 2);
    for (size_t i = 0; i < pairs.size(); ++i) pairs[i] = static_cast<uint32_t>(i);

    Keys owned;
    if (keys == nullptr && now.mesh != nullptr) {
        for (const Slice& current : slice(now)) {
            if (!current.corners.empty()) owned.push_back(current.key);
        }
    }
    const Keys& selected = keys != nullptr ? *keys : owned;
    for (const std::string& key : selected) {
        if (!sharp && find(key) == nullptr) continue;
        co_shading* store = open(key, now);
        check_result(co_shading_mark_sharp(store, edges.data(), static_cast<int64_t>(edges.size() / 3), pairs.data(),
                                           static_cast<int64_t>(count), sharp ? 1 : 0));
    }
}

void Shading::clear_sharp(const Keys* keys) {
    auto clear_one = [this](const std::string& key) {
        if (co_shading* store = find(key)) check_result(co_shading_clear_all_sharp(store));
    };
    if (keys != nullptr) {
        for (const std::string& key : *keys) clear_one(key);
    } else {
        for (const auto& entry : stores_) clear_one(entry.first);
    }
}

void Shading::clear_custom_normals(const View& now, const Keys* keys, const std::vector<int32_t>* faces) {
    sync(now);
    auto clear_one = [this](const std::string& key, const int32_t* ids, int64_t count) {
        if (co_shading* store = find(key)) {
            check_result(co_shading_clear_custom_normals(store, ids, count));
        }
    };
    if (faces == nullptr) {
        if (keys != nullptr) {
            for (const std::string& key : *keys) clear_one(key, nullptr, 0);
        } else {
            for (const auto& entry : stores_) clear_one(entry.first, nullptr, 0);
        }
    } else {
        const std::span<const int32_t> span(faces->data(), faces->size());
        for (const auto& [key, local] : own_faces(now, span)) {
            clear_one(key, local.data(), static_cast<int64_t>(local.size()));
        }
    }
}

std::vector<int32_t> Shading::faces_of(const View& now, const Keys* keys) {
    if (now.mesh == nullptr) return {};
    const std::span<const int32_t> triangles = view<int32_t>(now.mesh, CO_MESH_A_TRI_FACE_IDS);
    const std::vector<Span> sorted = sorted_spans(now.spans);
    std::set<int32_t> out;
    for (const int32_t face : triangles) {
        if (keys == nullptr) {
            out.insert(face);
            continue;
        }
        const Span* own = owner(sorted, face);
        const std::string key = own == nullptr ? std::string(kUnowned) : own->part;
        if (std::find(keys->begin(), keys->end(), key) != keys->end()) out.insert(face);
    }
    return {out.begin(), out.end()};
}

const std::vector<int16_t>* Shading::corner_normals(const View& now) {
    if (stores_.empty()) return nullptr;
    sync(now);
    if (now.mesh == nullptr) return nullptr;
    const std::span<const float> vertices = view<float>(now.mesh, CO_MESH_A_CORNER_POSITIONS);
    const size_t corner_count = vertices.size() / 3;
    if (corner_count == 0) return nullptr;

    bool have_output = false;
    for (const Slice& current : slice(now)) {
        co_shading* store = find(current.key);
        if (store == nullptr || current.corners.empty()) continue;
        const std::vector<uint32_t> smooth = read_smooth(store);
        bool any_smooth = false;
        for (const uint32_t word : smooth) {
            if (word != 0) {
                any_smooth = true;
                break;
            }
        }
        const int64_t custom_count = custom_normal_count(store);
        if (!any_smooth && custom_count == 0) continue;

        const std::vector<int16_t>* local = normals_of(current, store, normals_);
        std::vector<uint8_t> custom;
        if (custom_count > 0) custom = custom_corners(current, store);
        if (!have_output) {
            corners_.assign(corner_count * 2, kFlat);
            have_output = true;
        }
        for (size_t c = 0; c < current.corners.size(); ++c) {
            const int32_t face = current.corner_faces[c];
            bool face_smooth = false;
            if (face >= 0) {
                const size_t word = static_cast<size_t>(face >> 5);
                if (word < smooth.size()) {
                    face_smooth = ((smooth[word] >> static_cast<uint32_t>(face & 31)) & 1u) != 0;
                }
            }
            if (face_smooth || (custom_count > 0 && custom[c] != 0)) {
                const size_t global = static_cast<size_t>(current.corners[c]);
                corners_[global * 2] = (*local)[c * 2];
                corners_[global * 2 + 1] = (*local)[c * 2 + 1];
            }
        }
    }
    return have_output ? &corners_ : nullptr;
}

std::vector<Shading::Summary> Shading::summary(const View& now) {
    sync(now);
    const std::vector<Slice> slices = now.mesh == nullptr ? std::vector<Slice>() : slice(now);
    std::vector<std::string> keys;
    auto add_key = [&keys](const std::string& key) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    };
    for (const Slice& current : slices) add_key(current.key);
    for (const auto& entry : stores_) add_key(entry.first);

    std::vector<Summary> out;
    for (const std::string& key : keys) {
        const Slice* current = nullptr;
        for (const Slice& candidate : slices) {
            if (candidate.key == key) {
                current = &candidate;
                break;
            }
        }
        co_shading* store = find(key);
        const std::vector<int32_t> faces = current == nullptr ? std::vector<int32_t>() : distinct_faces(*current);
        int32_t smooth = 0;
        if (current != nullptr && store != nullptr) {
            for (const int32_t face : faces) {
                if (co_shading_is_smooth(store, face) == 1) ++smooth;
            }
        }
        if (current == nullptr && (store == nullptr || store_empty(store))) continue;

        Summary row;
        row.key = key;
        row.faces = size32(faces.size());
        row.smooth = smooth;
        if (store != nullptr) {
            row.sharp_edges = static_cast<int32_t>(sharp_count(store));
            row.custom_normals = static_cast<int32_t>(custom_normal_count(store));
            row.auto_smooth = co_shading_auto_smooth(store);
        }
        out.push_back(std::move(row));
    }
    return out;
}

const co_shading* Shading::store(const std::string& key) const {
    for (const auto& entry : stores_) {
        if (entry.first == key) return entry.second.get();
    }
    return nullptr;
}

bool Shading::State::same_as(const State& other) const {
    if (this == &other) return true;
    auto get = [](const State& state, const std::string& key) -> const Kept* {
        for (const auto& entry : state.stores) {
            if (entry.first == key) return &entry.second;
        }
        return nullptr;
    };

    for (const auto& [key, a] : stores) {
        const Kept* b = get(other, key);
        if (b == nullptr) {
            if (a && !store_empty(a.get())) return false;
        } else if (!a) {
            if (*b && !store_empty((*b).get())) return false;
        } else if (!*b) {
            if (!store_empty(a.get())) return false;
        } else if (!content_equal(a.get(), (*b).get())) {
            return false;
        }
    }
    for (const auto& [key, b] : other.stores) {
        if (get(*this, key) == nullptr && b && !store_empty(b.get())) return false;
    }
    return true;
}

Shading::State Shading::capture(const View& now) {
    sync(now);
    State out;
    for (const auto& [key, store] : stores_) {
        out.stores.emplace_back(key, keep_clone(co_shading_clone(store.get())));
    }
    return out;
}

void Shading::restore(const State& state, const View& now) {
    for (auto& entry : stores_) entry.second.reset();
    stores_.clear();
    for (const auto& [key, kept] : state.stores) {
        co_shading* raw = co_shading_clone(kept.get());
        if (raw == nullptr) throw std::bad_alloc();
        Store copy(raw);
        auto found = std::find_if(stores_.begin(), stores_.end(), [&key](const auto& entry) {
            return entry.first == key;
        });
        if (found == stores_.end()) {
            stores_.emplace_back(key, std::move(copy));
        } else {
            found->second = std::move(copy);
        }
    }
    baselines_.clear();
    normals_.clear();
    adopt(now);
}

void Shading::load(const co_doc* doc, const std::string& fallback, const View& now) {
    clear();
    if (doc == nullptr) return;
    if (document_shading_empty(doc) || (co_doc_flags(doc) & CO_DOC_HAS_MESH) == 0) return;

    auto put = [this](const std::string& key, co_shading* raw) {
        Store made(raw);
        if (store_empty(made.get())) return;
        auto found = std::find_if(stores_.begin(), stores_.end(), [&key](const auto& entry) {
            return entry.first == key;
        });
        if (found == stores_.end()) {
            stores_.emplace_back(key, std::move(made));
        } else {
            found->second = std::move(made);
        }
    };

    std::vector<PartData> parts = document_parts(doc);
    if (parts.empty()) {
        co_shading* raw = co_shading_from_doc(doc, nullptr, CO_SHADING_DEFAULT_WELD_EPSILON);
        if (raw == nullptr) throw Refused(MED_ERR_ARG, co_last_error());
        put(fallback, raw);
    } else {
        for (PartData& part : parts) {
            if (part.part.vertex_count <= 0) continue;
            co_shading* raw = co_shading_from_doc(doc, part.native_part(), CO_SHADING_DEFAULT_WELD_EPSILON);
            if (raw == nullptr) continue;
            put(part.key, raw);
        }
    }
    adopt(now);
}

void Shading::save(co_doc* doc, const View& now) {
    sync(now);
    if (!any() || doc == nullptr || (co_doc_flags(doc) & CO_DOC_HAS_MESH) == 0) return;

    std::vector<PartData> parts = document_parts(doc);
    const bool partless = parts.empty();
    std::set<std::string> entry_ids;
    for (const PartData& part : parts) entry_ids.insert(part.key);

    // Whole-document writes replace the section, so their store order is significant.
    for (const auto& [key, store] : stores_) {
        if (store_empty(store.get())) continue;
        if (partless || entry_ids.find(key) == entry_ids.end()) {
            if (partless || key == kUnowned) {
                check_result(co_shading_to_doc(store.get(), doc, nullptr));
            }
        }
    }
    for (PartData& part : parts) {
        co_shading* store = find(part.key);
        if (store == nullptr || store_empty(store) || part.part.vertex_count <= 0) continue;
        check_result(co_shading_to_doc(store, doc, part.native_part()));
    }
}

std::vector<Shading::Slice> Shading::slice(const View& input) {
    if (input.mesh == nullptr) return {};
    const std::span<const float> vertices = view<float>(input.mesh, CO_MESH_A_CORNER_POSITIONS);
    const std::span<const int32_t> indices = view<int32_t>(input.mesh, CO_MESH_A_TRI_INDICES);
    const std::span<const int32_t> tri_to_face = view<int32_t>(input.mesh, CO_MESH_A_TRI_FACE_IDS);
    const std::vector<Span> sorted = sorted_spans(input.spans);
    const size_t tris = tri_to_face.size();
    const size_t corners = vertices.size() / 3;

    std::vector<std::string> key_names;
    key_names.push_back(kUnowned);
    for (const Span& span : sorted) key_names.push_back(span.part);
    std::vector<int32_t> face_start_of_key(key_names.size(), 0);
    for (size_t i = 0; i < sorted.size(); ++i) face_start_of_key[i + 1] = sorted[i].face_start;

    std::vector<int32_t> tri_key(tris);
    std::map<int32_t, int32_t> face_key;
    for (size_t t = 0; t < tris; ++t) {
        const int32_t face = tri_to_face[t];
        auto found = face_key.find(face);
        if (found == face_key.end()) {
            const Span* own = owner(sorted, face);
            int32_t key = 0;
            if (own != nullptr) {
                const auto equal = std::find_if(sorted.begin(), sorted.end(), [&own](const Span& span) {
                    return same_span(span, *own);
                });
                key = equal == sorted.end() ? 0 : static_cast<int32_t>(equal - sorted.begin() + 1);
            }
            found = face_key.emplace(face, key).first;
        }
        tri_key[t] = found->second;
    }

    std::vector<int32_t> corner_key(corners, -1);
    std::vector<int32_t> corner_face_global(corners, 0);
    for (size_t t = 0; t < tris; ++t) {
        for (size_t c = 0; c < 3; ++c) {
            const int32_t vertex = indices[t * 3 + c];
            const size_t v = static_cast<size_t>(vertex);
            if (corner_key[v] < 0) {
                corner_key[v] = tri_key[t];
                corner_face_global[v] = tri_to_face[t];
            }
        }
    }

    const size_t key_count = key_names.size();
    std::vector<int32_t> corner_counts(key_count, 0);
    std::vector<int32_t> tri_counts(key_count, 0);
    for (size_t v = 0; v < corners; ++v) {
        if (corner_key[v] >= 0) ++corner_counts[static_cast<size_t>(corner_key[v])];
    }
    for (size_t t = 0; t < tris; ++t) ++tri_counts[static_cast<size_t>(tri_key[t])];

    std::vector<std::vector<int32_t>> global_corners(key_count);
    std::vector<std::vector<int32_t>> corner_faces(key_count);
    std::vector<std::vector<float>> positions(key_count);
    std::vector<std::vector<int32_t>> local_indices(key_count);
    std::vector<std::vector<int32_t>> local_faces(key_count);
    for (size_t k = 0; k < key_count; ++k) {
        const size_t corner_count = static_cast<size_t>(corner_counts[k]);
        const size_t triangle_count = static_cast<size_t>(tri_counts[k]);
        global_corners[k].resize(corner_count);
        corner_faces[k].resize(corner_count);
        positions[k].resize(corner_count * 3);
        local_indices[k].resize(triangle_count * 3);
        local_faces[k].resize(triangle_count);
    }

    std::vector<int32_t> local_of(corners, 0);
    std::vector<size_t> cursor(key_count, 0);
    for (size_t v = 0; v < corners; ++v) {
        const int32_t key = corner_key[v];
        if (key < 0) continue;
        const size_t k = static_cast<size_t>(key);
        const size_t i = cursor[k]++;
        local_of[v] = static_cast<int32_t>(i);
        global_corners[k][i] = static_cast<int32_t>(v);
        corner_faces[k][i] = java_sub(corner_face_global[v], face_start_of_key[k]);
        std::copy_n(vertices.data() + v * 3, 3, positions[k].data() + i * 3);
    }
    std::fill(cursor.begin(), cursor.end(), 0);
    for (size_t t = 0; t < tris; ++t) {
        const size_t k = static_cast<size_t>(tri_key[t]);
        const size_t i = cursor[k]++;
        for (size_t c = 0; c < 3; ++c) {
            const int32_t vertex = indices[t * 3 + c];
            local_indices[k][i * 3 + c] = local_of[static_cast<size_t>(vertex)];
        }
        local_faces[k][i] = java_sub(tri_to_face[t], face_start_of_key[k]);
    }

    std::vector<Slice> out;
    for (size_t k = 0; k < key_count; ++k) {
        if (k == 0 && corner_counts[0] == 0) continue;
        Slice made{key_names[k], std::move(global_corners[k]), std::move(corner_faces[k]),
                   std::move(positions[k]), std::move(local_indices[k]), std::move(local_faces[k])};
        auto found = std::find_if(out.begin(), out.end(), [&made](const Slice& old) { return old.key == made.key; });
        if (found == out.end()) {
            out.push_back(std::move(made));
        } else {
            *found = std::move(made);  // LinkedHashMap.put replaces the value without moving its key.
        }
    }
    return out;
}

co_shading* Shading::open(const std::string& key, const View& now) {
    if (co_shading* existing = find(key)) return existing;
    sync(now);
    co_shading* raw = co_shading_create(CO_SHADING_DEFAULT_WELD_EPSILON);
    if (raw == nullptr) throw std::bad_alloc();
    Store made(raw);
    stores_.emplace_back(key, std::move(made));
    if (now.mesh != nullptr) {
        for (const Slice& current : slice(now)) {
            if (current.key == key) {
                baselines_.insert_or_assign(key, Baseline{current.corner_faces, current.positions});
                break;
            }
        }
    }
    return raw;
}

co_shading* Shading::find(const std::string& key) {
    for (auto& entry : stores_) {
        if (entry.first == key) return entry.second.get();
    }
    return nullptr;
}

std::vector<std::pair<std::string, std::vector<int32_t>>> Shading::own_faces(const View& now,
                                                                               std::span<const int32_t> faces) {
    const std::vector<Span> sorted = sorted_spans(now.spans);
    std::vector<std::pair<std::string, std::vector<int32_t>>> out;
    for (const int32_t face : faces) {
        const Span* own = owner(sorted, face);
        const std::string key = own == nullptr ? std::string(kUnowned) : own->part;
        const int32_t local = own == nullptr ? face : java_sub(face, own->face_start);
        auto found = std::find_if(out.begin(), out.end(), [&key](const auto& entry) { return entry.first == key; });
        if (found == out.end()) {
            out.push_back({key, {local}});
        } else {
            found->second.push_back(local);
        }
    }
    return out;
}

}  // namespace mason::edit
