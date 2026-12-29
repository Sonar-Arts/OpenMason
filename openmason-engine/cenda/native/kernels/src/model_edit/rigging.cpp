#include "rigging.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace mason::edit {

namespace {

constexpr float kMoved = 1e-6f;  // of the model's units: less is no move of a vertex

bool same(V3 a, V3 b) {
    using cenda::model::jfloat_equals;
    return jfloat_equals(a.x, b.x) && jfloat_equals(a.y, b.y) && jfloat_equals(a.z, b.z);
}

int32_t need(int32_t result) {
    if (result < 0) throw Refused(MED_ERR_ARG, cr_last_error());
    return result;
}

void write(cr_skin* skin, const Weights::Rows& r) {
    need(cr_skin_import(skin, size32(r.vertices.size()), r.vertices.data(), r.offsets.data(), r.joints.data(), r.weights.data()));
}

std::string lower(std::string s) {
    for (char& c : s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return s;
}

// Java's Math.toDegrees, then to float.
float degrees(double radians) { return static_cast<float>(radians * (180.0 / std::numbers::pi)); }

}  // namespace

// ---- Sockets --------------------------------------------------------------------------------------------------------------------

bool Socket::operator==(const Socket& o) const {
    return id == o.id && name == o.name && part == o.part && part_name == o.part_name && same(position, o.position) && same(rotation, o.rotation) &&
           same(scale, o.scale);
}

const Socket& Rigging::socket(int32_t place) const {
    if (place < 0 || place >= size32(sockets().size())) throw Refused(MED_ERR_RANGE, "no socket " + std::to_string(place));
    return sockets()[static_cast<size_t>(place)];
}

int32_t Rigging::put_socket(Socket socket) {
    if (socket.id.empty()) throw Refused(MED_ERR_ARG, "a socket needs an id");
    std::vector<Socket>& all = sockets_.edit();
    std::erase_if(all, [&](const Socket& s) { return s.id == socket.id; });
    all.push_back(std::move(socket));
    return size32(all.size()) - 1;
}

void Rigging::remove_socket(int32_t place) {
    socket(place);
    std::vector<Socket>& all = sockets_.edit();
    all.erase(all.begin() + place);
}

int32_t Rigging::add_socket_on(std::span<const V3> polygon, V3 n, const std::string& id, const std::string& name, const Part* part) {
    Socket s;
    s.id = id;
    // Names are what a game looks sockets up by.
    const auto taken = [&](const std::string& wanted) {
        return std::ranges::any_of(sockets(), [&](const Socket& other) { return lower(other.name) == lower(wanted); });
    };
    s.name = name;
    for (int32_t i = 2; taken(s.name); ++i) s.name = name + "_" + std::to_string(i);
    if (part != nullptr) {
        s.part = part->id;
        s.part_name = part->name;
    }
    V3 sum{0, 0, 0};
    for (V3 p : polygon) sum = sum + p;
    const float by = 1.0f / static_cast<float>(polygon.size());
    s.position = sum * by;
    // Turned about X and Y only, so that it does not roll.
    s.rotation = {degrees(std::atan2(static_cast<double>(-n.y), static_cast<double>(n.z))),
                  degrees(std::atan2(static_cast<double>(n.x), std::sqrt(static_cast<double>(n.y * n.y + n.z * n.z)))), 0.0f};
    return put_socket(std::move(s));
}

// ---- In step with the parts --------------------------------------------------------------------------------------------------------

int32_t Rigging::follow(const Parts& parts) {
    std::vector<std::string> with_rows = data.parts();
    for (const Weights::Entry& e : weights.all()) with_rows.push_back(e.part);
    if (with_rows.empty() && known_.empty()) return 0;
    int32_t changed = 0;
    std::unordered_set<std::string> seen;
    for (const std::string& id : with_rows) {
        if (!seen.insert(id).second) continue;
        const bool weighted = weights.of(id) != nullptr;
        const int32_t place = parts.find(id);
        if (place < 0) {
            weights.drop(id);
            data.drop(id);
            known_.erase(id);
            changed |= MED_KEYS | (weighted ? MED_WEIGHTS : 0);
            continue;
        }
        const Shared<Geometry>& now = parts.at(place).geometry;
        const auto known = known_.find(id);
        if (known == known_.end()) {
            known_.emplace(id, now);
        } else if (!known->second.is(now)) {
            if (known->second->vertex_count() != now->vertex_count()) {
                weights.carry(id, known->second->positions, now->positions);
                data.renumber(id, nearest_vertices(known->second->positions, now->positions));
                changed |= MED_KEYS | (weighted ? MED_WEIGHTS : 0);
            }
            known->second = now;
        }
    }
    std::erase_if(known_, [&](const auto& k) { return !seen.contains(k.first); });
    return changed;
}

void Rigging::adopt(const Parts& parts) {
    known_.clear();
    placed_.clear();
    follow(parts);
}

const std::vector<float>& Rigging::positions(Parts& parts, int32_t part) {
    const Matrix matrix = parts.world(part);
    const Part& p = parts.at(part);
    Placed& kept = placed_[p.id];
    if (!kept.geometry.is(p.geometry) || !kept.matrix.same(matrix)) {
        kept = {p.geometry, matrix, p.geometry->positions};
        for (int64_t v = 0; v < p.geometry->vertex_count(); ++v) put(kept.positions.data(), v, matrix.point(at(kept.positions.data(), v)));
    }
    return kept.positions;
}

// ---- Weights ------------------------------------------------------------------------------------------------------------------------

int32_t Rigging::bind(Parts& parts, std::span<const int32_t> places, std::optional<std::span<const int32_t>> bones, float falloff, float min_weight,
                      int32_t max_joints) {
    for (int32_t p : places) parts.at(p);
    std::vector<int32_t> joints;  // of the rig: bones come after the parts
    if (bones) {
        for (int32_t b : *bones) skeleton.at(b);
    }
    for (int32_t b = 0; b < skeleton.count(); ++b) {
        if (!bones || std::ranges::find(*bones, b) != bones->end()) joints.push_back(parts.count() + b);
    }
    if (joints.empty()) throw Refused(MED_ERR_ARG, "Auto weights need at least one bone");
    const Rig rig = skeleton.rest_rig(parts);
    std::vector<int32_t> numbers;
    for (const Part& p : parts.all()) numbers.push_back(weights.joint(p.id));
    for (const Bone& b : skeleton.all()) numbers.push_back(weights.joint(b.id));
    int32_t written = 0;
    for (int32_t place : places) {
        const Part& p = parts.at(place);
        const int32_t n = p.geometry->vertex_count();
        if (n == 0) continue;
        const Weights::Skin fresh(cr_skin_create(n), cr_skin_destroy);
        if (fresh == nullptr) throw std::bad_alloc();
        need(cr_skin_auto_weights(fresh.get(), rig.get(), positions(parts, place).data(), 0, n, joints.data(), size32(joints.size()),
                                  std::max(0.0f, falloff), std::max(0.0f, min_weight), std::max(0, max_joints)));
        need(cr_skin_remap_joints(fresh.get(), numbers.data(), size32(numbers.size())));
        cr_skin* const skin = weights.edit(p.id, n);
        weights.clear(skin);
        const Weights::Rows rows = Weights::rows(fresh.get());
        write(skin, rows);
        written += size32(rows.vertices.size());
    }
    return written;
}

namespace {

// f(skin) for each of the parts that has one.
template <typename F>
int32_t each_skin(Weights& weights, const Parts& parts, std::span<const int32_t> places, F&& f) {
    int32_t sum = 0;
    for (int32_t place : places) {
        const Part& p = parts.at(place);
        if (weights.of(p.id) != nullptr) sum += f(weights.edit(p.id, p.geometry->vertex_count()));
    }
    return sum;
}

}  // namespace

int32_t Rigging::clear(const Parts& parts, std::span<const int32_t> places) {
    return each_skin(weights, parts, places, [&](cr_skin* skin) {
        const int32_t had = cr_skin_weighted_count(skin);
        weights.clear(skin);
        return had;
    });
}

int32_t Rigging::normalize(const Parts& parts, std::span<const int32_t> places) {
    return each_skin(weights, parts, places, [](cr_skin* skin) {
        need(cr_skin_normalize(skin));
        return cr_skin_weighted_count(skin);
    });
}

int32_t Rigging::prune(const Parts& parts, std::span<const int32_t> places, float below) {
    return each_skin(weights, parts, places, [&](cr_skin* skin) { return need(cr_skin_prune(skin, below)); });
}

// The number of each joint's partner on the other side, or its own.
std::vector<int32_t> Rigging::partners(const Parts& parts) {
    std::vector<std::pair<std::string, std::string>> of_parts, bones;  // id, name
    for (const Part& p : parts.all()) of_parts.emplace_back(p.id, p.name.value_or(""));
    for (const Bone& b : skeleton.all()) bones.emplace_back(b.id, b.name);
    for (const auto* list : {&of_parts, &bones}) {
        for (const auto& [id, name] : *list) weights.joint(id);
    }
    std::vector<int32_t> out(weights.joints().size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = size32(i);
    for (const auto* list : {&of_parts, &bones}) {
        std::unordered_map<std::string, const std::string*> exact, any_case;
        for (const auto& [id, name] : *list) {
            exact.try_emplace(name, &id);
            any_case.try_emplace(lower(name), &id);
        }
        for (const auto& [id, name] : *list) {
            const auto other = mirrored_name(name);
            if (!other) continue;
            auto found = exact.find(*other);
            if (found == exact.end()) {
                found = any_case.find(lower(*other));
                if (found == any_case.end()) continue;
            }
            out[static_cast<size_t>(weights.joint(id))] = weights.joint(*found->second);
        }
    }
    return out;
}

int32_t Rigging::mirror(Parts& parts, std::span<const int32_t> places, int32_t axis, int32_t from_sign, float tolerance) {
    struct Piece {
        int32_t place, start, count;
    };
    std::vector<Piece> pieces;
    int32_t total = 0;
    for (int32_t place : places) {
        const int32_t n = parts.at(place).geometry->vertex_count();
        if (n > 0) pieces.push_back({place, std::exchange(total, total + n), n});
    }
    if (pieces.empty()) return 0;
    // All of them as one: a left arm onto a right one.
    std::vector<float> xyz;
    const Weights::Skin all(cr_skin_create(total), cr_skin_destroy);
    if (all == nullptr) throw std::bad_alloc();
    for (const Piece& piece : pieces) {
        const std::vector<float>& own = positions(parts, piece.place);
        xyz.insert(xyz.end(), own.begin(), own.end());
        const cr_skin* const skin = weights.of(parts.at(piece.place).id);
        if (skin == nullptr) continue;
        Weights::Rows rows = Weights::rows(skin);
        for (int32_t& v : rows.vertices) v += piece.start;
        write(all.get(), rows);
    }
    const std::vector<int32_t> partner = partners(parts);
    const int32_t written =
        need(cr_skin_mirror(all.get(), xyz.data(), axis, from_sign, std::max(0.0f, tolerance), partner.data(), size32(partner.size())));
    if (written == 0) return 0;
    const Weights::Rows out = Weights::rows(all.get());
    size_t next = 0;
    for (const Piece& piece : pieces) {
        Weights::Rows mine;
        mine.offsets.push_back(0);
        for (; next < out.vertices.size() && out.vertices[next] < piece.start + piece.count; ++next) {
            mine.vertices.push_back(out.vertices[next] - piece.start);
            const auto from = out.offsets[next], to = out.offsets[next + 1];
            mine.joints.insert(mine.joints.end(), out.joints.begin() + from, out.joints.begin() + to);
            mine.weights.insert(mine.weights.end(), out.weights.begin() + from, out.weights.begin() + to);
            mine.offsets.push_back(size32(mine.joints.size()));
        }
        const std::string& id = parts.at(piece.place).id;
        if (weights.of(id) == nullptr && mine.vertices.empty()) continue;
        cr_skin* const skin = weights.edit(id, piece.count);
        weights.clear(skin);
        if (!mine.vertices.empty()) write(skin, mine);
    }
    return written;
}

int32_t Rigging::paint(Parts& parts, std::span<const int32_t> places, V3 center, float radius, const std::string& joint, int32_t mode,
                       float strength) {
    const int32_t number = weights.joint(joint);
    int32_t changed = 0;
    for (int32_t place : places) {
        const Part& p = parts.at(place);
        const int32_t n = p.geometry->vertex_count();
        if (!p.visible || n == 0) continue;
        const std::vector<float>& xyz = positions(parts, place);
        bool reaches = false;
        for (int32_t v = 0; v < n && !reaches; ++v) {
            const V3 d = at(xyz.data(), v) - center;
            reaches = d.x * d.x + d.y * d.y + d.z * d.z <= radius * radius;
        }
        if (!reaches) continue;
        const std::vector<int32_t> own(static_cast<size_t>(n), weights.joint(p.id));
        const bool smooth = mode == CR_PAINT_SMOOTH;
        const float at_center[3] = {center.x, center.y, center.z};
        changed += need(cr_skin_paint(weights.edit(p.id, n), xyz.data(), own.data(), smooth ? p.geometry->indices.data() : nullptr,
                                      smooth ? size32(p.geometry->indices.size()) : 0, nullptr, at_center, radius, number, mode, strength));
    }
    return changed;
}

std::vector<float> Rigging::weights_of(const Parts& parts, int32_t part, const std::string& joint) const {
    const Part& p = parts.at(part);
    const auto n = static_cast<size_t>(p.geometry->vertex_count());
    const bool own = p.id == joint;
    const cr_skin* const skin = weights.of(p.id);
    if (skin == nullptr || cr_skin_vertex_count(skin) != size32(n)) return std::vector<float>(n, own ? 1.0f : 0.0f);
    std::vector<float> out(n, 0.0f);
    // One that no weight names has a number of nobody's: those without weights still follow their part.
    const auto nobody = size32(weights.joints().size());
    const int32_t known = weights.find_joint(joint), number = known >= 0 ? known : nobody;
    const std::vector<int32_t> rigid(n, own ? number : nobody + 1);
    need(cr_skin_joint_weights(skin, number, rigid.data(), out.data()));
    return out;
}

// ---- A shape key from moved vertices ---------------------------------------------------------------------------------------------------

void Rigging::begin_key(const Parts& parts) {
    basis_.emplace();
    for (const Part& p : parts.all()) basis_->emplace_back(p.id, p.geometry->positions);
}

int32_t Rigging::capture_key(Parts& parts, std::string_view name, bool replace) {
    if (!basis_) throw Refused(MED_ERR_ARG, "no capture running: begin one first");
    std::vector<Moves> rows;
    std::vector<std::pair<int32_t, const std::vector<float>*>> back;
    for (const auto& [id, was] : *basis_) {
        const int32_t place = parts.find(id);
        if (place < 0) continue;
        const std::vector<float>& now = parts.at(place).geometry->positions;
        if (now.size() != was.size()) {
            throw Refused(MED_ERR_ARG, "part '" + parts.at(place).name.value_or(id) +
                                           "' changed its vertex count since the capture began; shape keys record vertex moves only");
        }
        if (now != was) back.emplace_back(place, &was);
        const Matrix world = parts.world(place);
        Moves m{id, {}, {}, {}, false};
        for (int32_t v = 0; v < size32(now.size() / 3); ++v) {
            const V3 to = at(now.data(), v), from = at(was.data(), v);
            if (to.x == from.x && to.y == from.y && to.z == from.z) continue;
            const V3 d = world.point(to) - world.point(from);
            if (std::fabs(d.x) <= kMoved && std::fabs(d.y) <= kMoved && std::fabs(d.z) <= kMoved) continue;
            m.vertices.push_back(v);
            m.moves.insert(m.moves.end(), {d.x, d.y, d.z});
        }
        if (!m.vertices.empty()) rows.push_back(std::move(m));
    }
    if (rows.empty()) throw Refused(MED_ERR_ARG, "no vertex moved since the capture began");
    const int32_t made = data.add_key(name, 0.0f, 0.0f, 1.0f, std::move(rows), replace);
    for (const auto& [place, was] : back) parts.set_positions(place, *was);
    basis_.reset();
    return made;
}

// ---- Undo ---------------------------------------------------------------------------------------------------------------------------------

bool Rigging::State::same_as(const State& o) const {
    return (bones.is(o.bones) || *bones == *o.bones) && (sockets.is(o.sockets) || *sockets == *o.sockets) && weights.same_as(o.weights) &&
           data.same_as(o.data);
}

int32_t Rigging::restore(const State& s) {
    int32_t changed = 0;
    if (!skeleton.capture().is(s.bones) || !sockets_.is(s.sockets)) changed |= MED_BONES;
    if (!weights.capture().same_as(s.weights)) changed |= MED_WEIGHTS;
    if (!data.capture().keys.is(s.data.keys) || !data.capture().groups.is(s.data.groups)) changed |= MED_KEYS;
    skeleton.restore(s.bones);
    sockets_ = s.sockets;
    weights.restore(s.weights);
    data.restore(s.data);
    return changed;
}

}  // namespace mason::edit
