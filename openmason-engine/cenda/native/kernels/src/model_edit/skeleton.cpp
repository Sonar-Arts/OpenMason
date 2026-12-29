#include "skeleton.hpp"

#include <algorithm>
#include <unordered_map>

namespace mason::edit {

namespace {

bool blank(const std::optional<std::string>& s) {
    return !s || std::ranges::all_of(*s, [](unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); });
}

bool same(V3 a, V3 b) {
    using cenda::model::jfloat_equals;
    return jfloat_equals(a.x, b.x) && jfloat_equals(a.y, b.y) && jfloat_equals(a.z, b.z);
}

cr_joint_desc joint_of(const Bone& b, int32_t parent) {
    cr_joint_desc d{};
    d.parent = parent;
    d.kind = CR_JOINT_BONE;
    put(d.origin, 0, b.origin);
    put(d.pos, 0, b.position);
    put(d.rot_deg, 0, b.rotation);
    std::ranges::fill(d.scale, 1.0f);
    put(d.endpoint, 0, b.endpoint);
    return d;
}

Rig make_rig(const std::vector<cr_joint_desc>& joints, const std::vector<const char*>& ids, const std::vector<const char*>& names) {
    Rig rig(cr_rig_create(joints.data(), size32(joints.size()), ids.data(), names.data()));
    if (rig == nullptr) throw Refused(MED_ERR_ARG, cr_last_error());
    return rig;
}

}  // namespace

bool Bone::operator==(const Bone& o) const {
    return id == o.id && name == o.name && parent == o.parent && same(origin, o.origin) && same(position, o.position) &&
           same(rotation, o.rotation) && same(endpoint, o.endpoint);
}

const Bone& Skeleton::at(int32_t bone) const {
    if (bone < 0 || bone >= count()) throw Refused(MED_ERR_RANGE, "no bone " + std::to_string(bone));
    return (*bones_)[static_cast<size_t>(bone)];
}

int32_t Skeleton::find(std::string_view id) const {
    const auto found = std::ranges::find(*bones_, id, &Bone::id);
    return found != bones_->end() ? static_cast<int32_t>(found - bones_->begin()) : -1;
}

void Skeleton::replace(std::vector<Bone> bones) {
    bones_ = Shared(std::move(bones));
    solved_ = false;
}

int32_t Skeleton::put(Bone bone) {
    if (bone.id.empty()) throw Refused(MED_ERR_ARG, "a bone needs an id");
    int32_t place = find(bone.id);
    std::vector<Bone>& all = bones_.edit();
    if (place < 0) {
        place = size32(all.size());
        all.push_back(std::move(bone));
    } else {
        all[static_cast<size_t>(place)] = std::move(bone);
    }
    solved_ = false;
    return place;
}

void Skeleton::remove(int32_t bone) {
    const std::string gone = at(bone).id;
    std::vector<Bone>& all = bones_.edit();
    all.erase(all.begin() + bone);
    for (Bone& b : all) {
        if (b.parent == gone) b.parent.reset();
    }
    solved_ = false;
}

bool Skeleton::hangs_from(int32_t bone, int32_t other) const {
    for (int32_t steps = 0; bone >= 0 && steps <= count(); ++steps) {
        if (bone == other) return true;
        const Bone& b = at(bone);
        bone = b.parent ? find(*b.parent) : -1;
    }
    return false;
}

void Skeleton::restore(const State& s) {
    if (bones_.is(s)) return;
    bones_ = s;
    solved_ = false;
}

void Skeleton::solve() {
    if (solved_) return;
    const std::vector<Bone>& all = *bones_;
    const size_t n = all.size();
    std::unordered_map<std::string, int32_t> by_id;
    for (size_t i = 0; i < n; ++i) by_id[all[i].id] = size32(i);
    std::vector<int32_t> parent(n, -1);
    for (size_t i = 0; i < n; ++i) {
        if (blank(all[i].parent)) continue;
        const auto found = by_id.find(*all[i].parent);
        if (found != by_id.end() && found->second != size32(i)) parent[i] = found->second;
    }
    // A circle is cut at the bone where a walk up meets itself.
    enum { untouched, walked, done };
    std::vector<int32_t> state(n, untouched);
    for (size_t start = 0; start < n; ++start) {
        std::vector<size_t> walk;
        for (auto at = size32(start); at >= 0 && state[static_cast<size_t>(at)] == untouched;) {
            const auto i = static_cast<size_t>(at);
            state[i] = walked;
            walk.push_back(i);
            if (parent[i] >= 0 && state[static_cast<size_t>(parent[i])] == walked) parent[i] = -1;
            at = parent[i];
        }
        for (size_t i : walk) state[i] = done;
    }
    first_.assign(n, 0);
    for (size_t i = 0; i < n; ++i) {
        int32_t top = size32(i);
        while (parent[static_cast<size_t>(top)] >= 0) top = parent[static_cast<size_t>(top)];
        first_[i] = top;
    }
    heads_.clear();
    tails_.clear();
    if (n > 0) {
        std::vector<cr_joint_desc> joints;
        std::vector<const char*> ids, names;
        for (size_t i = 0; i < n; ++i) {
            joints.push_back(joint_of(all[i], parent[i]));
            ids.push_back(all[i].id.c_str());
            names.push_back(all[i].name.c_str());
        }
        const Rig rig = make_rig(joints, ids, names);
        std::vector<float> heads(n * 16), tails(n * 16);
        if (cr_rig_rest_world(rig.get(), heads.data(), tails.data()) != CR_OK) throw Refused(MED_ERR_ARG, cr_last_error());
        for (size_t i = 0; i < n; ++i) {
            heads_.push_back(Matrix::read(heads.data() + i * 16));
            tails_.push_back(Matrix::read(tails.data() + i * 16));
        }
    }
    solved_ = true;
}

Matrix Skeleton::frame(int32_t bone, bool tail, Parts& parts) {
    at(bone);
    solve();
    const auto i = static_cast<size_t>(bone);
    const Matrix own = tail ? tails_[i] : heads_[i];
    const Bone& first = (*bones_)[static_cast<size_t>(first_[i])];
    if (blank(first.parent) || find(*first.parent) >= 0) return own;
    const int32_t part = parts.find(*first.parent);
    if (part < 0 || !resolving_.insert(first.id).second) return own;
    const std::string asked = first.id;
    Matrix outer;
    try {
        outer = parts.world(part);
    } catch (...) {
        resolving_.erase(asked);
        throw;
    }
    resolving_.erase(asked);
    return outer * own;
}

std::optional<Matrix> Skeleton::parent_frame(const std::string& id, Parts& parts) {
    const int32_t bone = find(id);
    if (bone < 0) return std::nullopt;
    Matrix m = frame(bone, true, parts);
    m.known = 0;  // as the matrices of a host's parents: files keep their bytes
    return m;
}

Rig Skeleton::rest_rig(const Parts& parts) const {
    std::unordered_map<std::string, int32_t> part_at, bone_at;
    for (int32_t p = 0; p < parts.count(); ++p) part_at.try_emplace(parts.at(p).id, p);
    for (int32_t b = 0; b < count(); ++b) bone_at.try_emplace(at(b).id, parts.count() + b);
    auto parent_of = [&](const std::optional<std::string>& id, int32_t self) {
        if (blank(id)) return -1;
        int32_t place = -1;
        if (const auto part = part_at.find(*id); part != part_at.end()) place = part->second;
        else if (const auto bone = bone_at.find(*id); bone != bone_at.end()) place = bone->second;
        return place == self ? -1 : place;
    };
    std::vector<cr_joint_desc> joints;
    std::vector<const char*> ids, names;
    for (int32_t p = 0; p < parts.count(); ++p) {
        const Part& part = parts.at(p);
        cr_joint_desc d{};
        d.parent = parent_of(part.parent, p);
        d.kind = CR_JOINT_PART;
        d.flags = part.geometry->vertex_count() > 0 ? static_cast<uint32_t>(CR_JOINT_HAS_GEOMETRY) : 0u;
        edit::put(d.origin, 0, part.placement.origin);
        edit::put(d.pos, 0, part.placement.position);
        edit::put(d.rot_deg, 0, part.placement.rotation);
        edit::put(d.scale, 0, part.placement.scale);
        joints.push_back(d);
        ids.push_back(part.id.c_str());
        names.push_back(part.name ? part.name->c_str() : "");
    }
    for (int32_t b = 0; b < count(); ++b) {
        joints.push_back(joint_of(at(b), parent_of(at(b).parent, parts.count() + b)));
        ids.push_back(at(b).id.c_str());
        names.push_back(at(b).name.c_str());
    }
    return make_rig(joints, ids, names);
}

}  // namespace mason::edit
