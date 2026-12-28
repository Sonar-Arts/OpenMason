#include <cstdint>

#include "model/mesh_file.hpp"

#include "cenda/rig.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

using Doc = Handle<co_doc, co_doc_destroy>;
using Mesh = Handle<co_mesh, co_mesh_destroy>;
using Rig = Handle<cr_rig, cr_rig_destroy>;
using Bytes = Handle<co_bytes, co_bytes_destroy>;
using Snapshot = Handle<med_snapshot, med_snapshot_destroy>;

std::string text(const char* s) { return s ? std::string(s) : std::string(); }

[[noreturn]] void med_fail() {
    const char* why = med_last_error();
    throw std::runtime_error(why && *why ? why : "model edit failed");
}
[[noreturn]] void co_fail() {
    const char* why = co_last_error();
    throw std::runtime_error(why && *why ? why : "model file failed");
}
[[noreturn]] void cr_fail() {
    const char* why = cr_last_error();
    throw std::runtime_error(why && *why ? why : "rig failed");
}
void med_ok(std::int32_t rc) { if (rc != MED_OK) med_fail(); }
void med_nonnegative(std::int32_t rc) { if (rc < 0) med_fail(); }
void co_ok(std::int32_t rc) { if (rc != CO_OK) co_fail(); }
void cr_ok(std::int32_t rc) { if (rc != CR_OK) cr_fail(); }

bool java_float_equal(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
    std::uint32_t aa = 0, bb = 0;
    std::memcpy(&aa, &a, sizeof aa);
    std::memcpy(&bb, &b, sizeof bb);
    return aa == bb;
}
std::int32_t java_add(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
std::int32_t java_sub(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a) - static_cast<std::uint32_t>(b));
}
std::int32_t java_mul(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}
bool blank(std::string_view s) {
    return std::ranges::all_of(s, [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
}

template <typename T>
struct DocArray {
    std::vector<T> values;
    bool present = false;
};
template <typename T>
DocArray<T> doc_array(const co_doc* doc, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t n = co_doc_mesh_array(doc, which, &data);
    DocArray<T> out;
    out.present = n >= 0;
    if (n <= 0) return out;
    if (!data) throw std::runtime_error("the model mesh array is missing");
    out.values.resize(static_cast<std::size_t>(n));
    std::memcpy(out.values.data(), data, out.values.size() * sizeof(T));
    return out;
}

template <typename T, typename Get>
std::vector<T> records(const co_doc* doc, Get get) {
    const std::int32_t n = get(doc, nullptr, 0);
    if (n < 0) co_fail();
    std::vector<T> out(static_cast<std::size_t>(n));
    if (n > 0) {
        const std::int32_t got = get(doc, out.data(), n);
        if (got < 0) co_fail();
        out.resize(static_cast<std::size_t>(std::min(got, n)));
    }
    return out;
}

std::string bytes_of(const std::uint8_t* data, std::int64_t size) {
    if (size <= 0) return {};
    if (!data) co_fail();
    return {reinterpret_cast<const char*>(data), static_cast<std::size_t>(size)};
}

struct Vec3 {
    float x, y, z;
};

// The property bits and operation order are JOML 1.10.9's. In particular, its
// restWorld matrices are read with determineProperties(), not with native bits.
struct Matrix {
    enum { PERSPECTIVE = 1, AFFINE = 2, IDENTITY = 4, TRANSLATION = 8, ORTHONORMAL = 16 };
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    std::int32_t known = IDENTITY | AFFINE | TRANSLATION | ORTHONORMAL;

    static Matrix of(const float* v, std::int32_t properties) {
        Matrix r;
        std::memcpy(r.m, v, sizeof r.m);
        r.known = properties;
        return r;
    }
    static std::int32_t determine(const float* v) {
        const Matrix x = of(v, 0);
        const auto at = [&](int c, int r) { return x.m[c][r]; };
        std::int32_t p = 0;
        if (at(0, 3) == 0.0f && at(1, 3) == 0.0f) {
            if (at(2, 3) == 0.0f && at(3, 3) == 1.0f) {
                p |= AFFINE;
                if (at(0, 0) == 1.0f && at(0, 1) == 0.0f && at(0, 2) == 0.0f && at(1, 0) == 0.0f &&
                    at(1, 1) == 1.0f && at(1, 2) == 0.0f && at(2, 0) == 0.0f && at(2, 1) == 0.0f && at(2, 2) == 1.0f) {
                    p |= TRANSLATION | ORTHONORMAL;
                    if (at(3, 0) == 0.0f && at(3, 1) == 0.0f && at(3, 2) == 0.0f) p |= IDENTITY;
                }
            } else if (at(0, 1) == 0.0f && at(0, 2) == 0.0f && at(1, 0) == 0.0f && at(1, 2) == 0.0f &&
                       at(2, 0) == 0.0f && at(2, 1) == 0.0f && at(3, 0) == 0.0f && at(3, 1) == 0.0f && at(3, 3) == 0.0f) {
                p |= PERSPECTIVE;
            }
        }
        return p;
    }
    static Matrix from16(const float* v) { return of(v, determine(v)); }
    bool knows(std::int32_t what) const { return (known & what) != 0; }
    bool is_identity() const {
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                if (m[c][r] != (c == r ? 1.0f : 0.0f)) return false;
        return true;
    }

    Matrix& translate(float x, float y, float z) {
        if (knows(IDENTITY)) {
            m[3][0] = x;
            m[3][1] = y;
            m[3][2] = z;
            known = AFFINE | TRANSLATION | ORTHONORMAL;
            return *this;
        }
        for (int r = 0; r < 4; ++r) m[3][r] = m[0][r] * x + (m[1][r] * y + (m[2][r] * z + m[3][r]));
        known &= ~(PERSPECTIVE | IDENTITY);
        return *this;
    }
    Matrix& rotate(int axis, float degrees) {
        constexpr double radians = 0.017453292519943295;
        const float angle = static_cast<float>(static_cast<double>(degrees) * radians);
        const float s = static_cast<float>(std::sin(static_cast<double>(angle)));
        const float c = cos_from_sin(s, angle);
        const int a = (axis + 1) % 3, b = (axis + 2) % 3;
        if (knows(IDENTITY | TRANSLATION)) {
            m[a][a] = c;
            m[a][b] = s;
            m[b][a] = -s;
            m[b][b] = c;
            known = AFFINE | ORTHONORMAL;
            return *this;
        }
        for (int r = 0; r < 4; ++r) {
            const float va = m[a][r], vb = m[b][r];
            m[a][r] = va * c + vb * s;
            m[b][r] = va * -s + vb * c;
        }
        known &= ~(PERSPECTIVE | IDENTITY | TRANSLATION);
        return *this;
    }
    Matrix& scale(Vec3 by) {
        const bool rigid = std::fabs(by.x) == 1.0f && std::fabs(by.y) == 1.0f && std::fabs(by.z) == 1.0f;
        const float f[3] = {by.x, by.y, by.z};
        if (knows(IDENTITY)) {
            for (int c = 0; c < 3; ++c) m[c][c] = f[c];
            known = AFFINE | (rigid ? ORTHONORMAL : 0);
            return *this;
        }
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 4; ++r) m[c][r] *= f[c];
        known &= ~(PERSPECTIVE | IDENTITY | TRANSLATION | (rigid ? 0 : ORTHONORMAL));
        return *this;
    }
    Matrix operator*(const Matrix& o) const {
        if (knows(IDENTITY)) return o;
        if (o.knows(IDENTITY)) return *this;
        Matrix r;
        if (knows(TRANSLATION) && o.knows(AFFINE)) {
            r = o;
            for (int c = 0; c < 4; ++c) r.m[c][3] = m[c][3];
            for (int k = 0; k < 3; ++k) r.m[3][k] = o.m[3][k] + m[3][k];
            r.known = AFFINE | (o.known & ORTHONORMAL);
            return r;
        }
        const bool affine = o.knows(AFFINE);
        for (int c = 0; c < 4; ++c) {
            const float* v = o.m[c];
            for (int k = 0; k < 4; ++k) {
                if (affine && c < 3)
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + m[2][k] * v[2]);
                else if (affine)
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + (m[2][k] * v[2] + m[3][k]));
                else
                    r.m[c][k] = m[0][k] * v[0] + (m[1][k] * v[1] + (m[2][k] * v[2] + m[3][k] * v[3]));
            }
        }
        if (affine && knows(AFFINE)) {
            for (int c = 0; c < 4; ++c) r.m[c][3] = m[c][3];
            r.known = AFFINE | (known & o.known & ORTHONORMAL);
        } else {
            r.known = affine ? known & ~(IDENTITY | PERSPECTIVE | TRANSLATION | ORTHONORMAL) : 0;
        }
        return r;
    }

    Matrix inverse() const {
        if (knows(IDENTITY)) return {};
        Matrix r;
        if (knows(TRANSLATION)) {
            r = *this;
            for (int k = 0; k < 3; ++k) r.m[3][k] = -m[3][k];
            r.known = AFFINE | TRANSLATION | ORTHONORMAL;
            return r;
        }
        if (knows(ORTHONORMAL)) {
            for (int c = 0; c < 3; ++c) {
                for (int k = 0; k < 3; ++k) r.m[c][k] = m[k][c];
                r.m[3][c] = -(m[c][0] * m[3][0] + m[c][1] * m[3][1] + m[c][2] * m[3][2]);
            }
            r.known = AFFINE | ORTHONORMAL;
            return r;
        }
        const float m00 = m[0][0], m01 = m[0][1], m02 = m[0][2], m10 = m[1][0], m11 = m[1][1], m12 = m[1][2];
        const float m20 = m[2][0], m21 = m[2][1], m22 = m[2][2], m30 = m[3][0], m31 = m[3][1], m32 = m[3][2];
        if (knows(AFFINE)) {
            const float m11m00 = m00 * m11, m10m01 = m01 * m10, m10m02 = m02 * m10;
            const float m12m00 = m00 * m12, m12m01 = m01 * m12, m11m02 = m02 * m11;
            const float det = (m11m00 - m10m01) * m22 + (m10m02 - m12m00) * m21 + (m12m01 - m11m02) * m20;
            const float s = 1.0f / det;
            const float m10m22 = m10 * m22, m10m21 = m10 * m21, m11m22 = m11 * m22;
            const float m11m20 = m11 * m20, m12m21 = m12 * m21, m12m20 = m12 * m20;
            const float m20m02 = m20 * m02, m20m01 = m20 * m01, m21m02 = m21 * m02;
            const float m21m00 = m21 * m00, m22m01 = m22 * m01, m22m00 = m22 * m00;
            r.m[0][0] = (m11m22 - m12m21) * s;
            r.m[0][1] = (m21m02 - m22m01) * s;
            r.m[0][2] = (m12m01 - m11m02) * s;
            r.m[1][0] = (m12m20 - m10m22) * s;
            r.m[1][1] = (m22m00 - m20m02) * s;
            r.m[1][2] = (m10m02 - m12m00) * s;
            r.m[2][0] = (m10m21 - m11m20) * s;
            r.m[2][1] = (m20m01 - m21m00) * s;
            r.m[2][2] = (m11m00 - m10m01) * s;
            r.m[3][0] = (m10m22 * m31 - m10m21 * m32 + m11m20 * m32 - m11m22 * m30 + m12m21 * m30 - m12m20 * m31) * s;
            r.m[3][1] = (m20m02 * m31 - m20m01 * m32 + m21m00 * m32 - m21m02 * m30 + m22m01 * m30 - m22m00 * m31) * s;
            r.m[3][2] = (m11m02 * m30 - m12m01 * m30 + m12m00 * m31 - m10m02 * m31 + m10m01 * m32 - m11m00 * m32) * s;
            r.known = AFFINE;
            return r;
        }
        double a[16], inv[16];
        for (int i = 0; i < 16; ++i) a[i] = m[i / 4][i % 4];
        const auto minor3 = [&](int row, int col) {
            double v[9];
            int n = 0;
            for (int c = 0; c < 4; ++c)
                for (int k = 0; k < 4; ++k)
                    if (c != col && k != row) v[n++] = a[c * 4 + k];
            return v[0] * (v[4] * v[8] - v[5] * v[7]) - v[1] * (v[3] * v[8] - v[5] * v[6]) +
                   v[2] * (v[3] * v[7] - v[4] * v[6]);
        };
        double det = 0;
        for (int c = 0; c < 4; ++c)
            for (int k = 0; k < 4; ++k) inv[k * 4 + c] = ((c + k) % 2 == 0 ? 1.0 : -1.0) * minor3(k, c);
        for (int k = 0; k < 4; ++k) det += a[k] * inv[k * 4];
        for (int i = 0; i < 16; ++i) r.m[i / 4][i % 4] = static_cast<float>(inv[i] / det);
        r.known = 0;
        return r;
    }

private:
    static float cos_from_sin(float s, float angle) {
        constexpr float pi = 3.14159265358979323846f;
        constexpr float two_pi = 3.14159265358979323846f * 2.0f;
        constexpr float half_pi = 3.14159265358979323846f * 0.5f;
        const float c = static_cast<float>(std::sqrt(static_cast<double>(1.0f - s * s)));
        const float a = angle + half_pi;
        float b = a - static_cast<float>(jd2i(static_cast<double>(a / two_pi))) * two_pi;
        if (b < 0.0f) b = two_pi + b;
        return b >= pi ? -c : c;
    }
    static std::int32_t jd2i(double d) {
        if (d != d) return 0;
        if (d >= 2147483647.0) return std::numeric_limits<std::int32_t>::max();
        if (d <= -2147483648.0) return std::numeric_limits<std::int32_t>::min();
        return static_cast<std::int32_t>(d);
    }
};

std::array<float, 4> transform4(const Matrix& m, std::array<float, 4> v) {
    if (m.knows(Matrix::IDENTITY)) return v;
    const float x = v[0], y = v[1], z = v[2], w = v[3];
    if (m.knows(Matrix::TRANSLATION)) {
        v[0] = m.m[3][0] * w + x;
        v[1] = m.m[3][1] * w + y;
        v[2] = m.m[3][2] * w + z;
        return v;
    }
    v[0] = m.m[0][0] * x + (m.m[1][0] * y + (m.m[2][0] * z + m.m[3][0] * w));
    v[1] = m.m[0][1] * x + (m.m[1][1] * y + (m.m[2][1] * z + m.m[3][1] * w));
    v[2] = m.m[0][2] * x + (m.m[1][2] * y + (m.m[2][2] * z + m.m[3][2] * w));
    if (!m.knows(Matrix::AFFINE)) v[3] = m.m[0][3] * x + (m.m[1][3] * y + (m.m[2][3] * z + m.m[3][3] * w));
    return v;
}

Matrix placement_matrix(const co_part& p) {
    Matrix m;
    m.translate(p.origin[0] + p.pos[0], p.origin[1] + p.pos[1], p.origin[2] + p.pos[2]);
    m.rotate(0, p.rot[0]);
    m.rotate(1, p.rot[1]);
    m.rotate(2, p.rot[2]);
    m.scale({p.scale[0], p.scale[1], p.scale[2]});
    m.translate(-p.origin[0], -p.origin[1], -p.origin[2]);
    return m;
}

}  // namespace
namespace {

struct RigInput {
    std::string id, name;
    cr_joint_desc desc{};
};

Rig create_rig(const std::vector<RigInput>& inputs) {
    if (inputs.empty()) return {};
    std::vector<cr_joint_desc> descs;
    std::vector<const char*> ids, names;
    descs.reserve(inputs.size());
    ids.reserve(inputs.size());
    names.reserve(inputs.size());
    for (const RigInput& in : inputs) {
        descs.push_back(in.desc);
        ids.push_back(in.id.c_str());
        names.push_back(in.name.c_str());
    }
    return Rig(cr_rig_create(descs.data(), static_cast<std::int32_t>(descs.size()), ids.data(), names.data()));
}

std::vector<float> rest_world(const cr_rig* rig, bool child) {
    const std::int32_t n = cr_rig_joint_count(rig);
    if (n < 0) cr_fail();
    std::vector<float> out(static_cast<std::size_t>(n) * 16);
    const std::int32_t rc = child ? cr_rig_rest_world(rig, nullptr, out.data()) : cr_rig_rest_world(rig, out.data(), nullptr);
    cr_ok(rc);
    return out;
}

using IdMap = std::unordered_map<std::string, std::int32_t>;
std::int32_t parent_of(const std::string& parent, std::int32_t self, const IdMap& parts, const IdMap& bones) {
    if (blank(parent)) return -1;
    std::int32_t result = -1;
    if (const auto part_it = parts.find(parent); part_it != parts.end()) {
        result = part_it->second;
    } else if (const auto bone_it = bones.find(parent); bone_it != bones.end()) {
        result = bone_it->second;
    }
    return result == self ? -1 : result;
}

void copy3(float* out, const float* in) { std::copy_n(in, 3, out); }

Rig unified_rig(const std::vector<co_part>& parts, const std::vector<co_bone>& bones) {
    IdMap part_index, bone_index;
    for (std::size_t i = 0; i < parts.size(); ++i) part_index.try_emplace(text(parts[i].id), static_cast<std::int32_t>(i));
    for (std::size_t b = 0; b < bones.size(); ++b)
        bone_index.try_emplace(text(bones[b].id), static_cast<std::int32_t>(parts.size() + b));
    std::vector<RigInput> inputs;
    inputs.reserve(parts.size() + bones.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const co_part& p = parts[i];
        RigInput in;
        in.id = text(p.id);
        in.name = text(p.name);
        in.desc.parent = parent_of(text(p.parent_id), static_cast<std::int32_t>(i), part_index, bone_index);
        in.desc.kind = CR_JOINT_PART;
        in.desc.flags = CR_JOINT_HAS_GEOMETRY;
        copy3(in.desc.origin, p.origin);
        copy3(in.desc.pos, p.pos);
        copy3(in.desc.rot_deg, p.rot);
        copy3(in.desc.scale, p.scale);
        inputs.push_back(std::move(in));
    }
    for (std::size_t b = 0; b < bones.size(); ++b) {
        const co_bone& bone = bones[b];
        const std::int32_t self = static_cast<std::int32_t>(parts.size() + b);
        RigInput in;
        in.id = text(bone.id);
        in.name = text(bone.name);
        in.desc.parent = parent_of(text(bone.parent_bone_id), self, part_index, bone_index);
        in.desc.kind = CR_JOINT_BONE;
        std::ranges::fill(in.desc.scale, 1.0f);
        copy3(in.desc.origin, bone.origin);
        copy3(in.desc.pos, bone.pos);
        copy3(in.desc.rot_deg, bone.rot);
        copy3(in.desc.endpoint, bone.endpoint);
        inputs.push_back(std::move(in));
    }
    Rig rig = create_rig(inputs);
    if (!rig) cr_fail();
    return rig;
}

std::map<std::string, Matrix> effective_matrices(const std::vector<co_part>& parts, const std::vector<co_bone>& bones) {
    std::map<std::string, Matrix> out;
    if (parts.empty()) return out;
    Rig rig = unified_rig(parts, bones);
    const std::vector<float> world = rest_world(rig.get(), false);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::string id = text(parts[i].id);
        if (!out.contains(id)) out.emplace(id, Matrix::from16(world.data() + i * 16));
    }
    return out;
}

}  // namespace

struct BoneFrames {
    struct Bone {
        std::string id, name, parent;
        std::array<float, 3> origin{}, pos{}, rot{}, endpoint{};
    };
    med_model* model = nullptr;
    std::vector<Bone> bones;
    std::unordered_map<std::string, std::int32_t> by_id;
    std::vector<std::int32_t> parent, root;
    std::vector<Matrix> tail;
    std::unordered_set<std::string> resolving;
    std::string error;

    explicit BoneFrames(const std::vector<co_bone>& records);
    std::int32_t tail_for(const char* id, float out[16]) noexcept;
    static std::int32_t parent_callback(void* user, const char* id, float out[16]) noexcept;
};

void check_bones(const std::shared_ptr<BoneFrames>& bones) {
    if (!bones || bones->error.empty()) return;
    std::string error = std::exchange(bones->error, {});
    throw std::runtime_error(error);
}

BoneFrames::BoneFrames(const std::vector<co_bone>& records) {
    bones.reserve(records.size());
    for (const co_bone& record : records) {
        Bone b;
        b.id = text(record.id);
        b.name = text(record.name);
        b.parent = text(record.parent_bone_id);
        std::copy_n(record.origin, 3, b.origin.begin());
        std::copy_n(record.pos, 3, b.pos.begin());
        std::copy_n(record.rot, 3, b.rot.begin());
        std::copy_n(record.endpoint, 3, b.endpoint.begin());
        by_id[b.id] = static_cast<std::int32_t>(bones.size());
        bones.push_back(std::move(b));
    }
    if (bones.empty()) return;
    const std::int32_t n = static_cast<std::int32_t>(bones.size());
    parent.assign(bones.size(), -1);
    root.resize(bones.size());
    for (std::int32_t i = 0; i < n; ++i) {
        if (blank(bones[static_cast<std::size_t>(i)].parent)) continue;
        const auto it = by_id.find(bones[static_cast<std::size_t>(i)].parent);
        if (it != by_id.end() && it->second != i) parent[static_cast<std::size_t>(i)] = it->second;
    }
    // BoneStore cuts a cycle at the joint where its walk detects it.
    std::vector<std::int32_t> state(bones.size(), 0);
    for (std::int32_t start = 0; start < n; ++start) {
        if (state[static_cast<std::size_t>(start)] != 0) continue;
        std::vector<std::int32_t> walk;
        std::int32_t cur = start;
        while (cur >= 0 && state[static_cast<std::size_t>(cur)] == 0) {
            state[static_cast<std::size_t>(cur)] = 1;
            walk.push_back(cur);
            std::int32_t next = parent[static_cast<std::size_t>(cur)];
            if (next >= 0 && state[static_cast<std::size_t>(next)] == 1) {
                parent[static_cast<std::size_t>(cur)] = -1;
                next = -1;
            }
            cur = next;
        }
        for (const std::int32_t w : walk) state[static_cast<std::size_t>(w)] = 2;
    }
    for (std::int32_t i = 0; i < n; ++i) {
        std::int32_t r = i;
        while (parent[static_cast<std::size_t>(r)] >= 0) r = parent[static_cast<std::size_t>(r)];
        root[static_cast<std::size_t>(i)] = r;
    }
    std::vector<RigInput> inputs;
    inputs.reserve(bones.size());
    for (std::int32_t i = 0; i < n; ++i) {
        const Bone& b = bones[static_cast<std::size_t>(i)];
        RigInput in;
        in.id = b.id;
        in.name = b.name;
        in.desc.parent = parent[static_cast<std::size_t>(i)];
        in.desc.kind = CR_JOINT_BONE;
        std::ranges::fill(in.desc.scale, 1.0f);
        std::copy(b.origin.begin(), b.origin.end(), in.desc.origin);
        std::copy(b.pos.begin(), b.pos.end(), in.desc.pos);
        std::copy(b.rot.begin(), b.rot.end(), in.desc.rot_deg);
        std::copy(b.endpoint.begin(), b.endpoint.end(), in.desc.endpoint);
        inputs.push_back(std::move(in));
    }
    Rig rig = create_rig(inputs);
    if (!rig) cr_fail();
    const std::vector<float> frames = rest_world(rig.get(), true);
    tail.reserve(bones.size());
    for (std::size_t i = 0; i < bones.size(); ++i) tail.push_back(Matrix::from16(frames.data() + i * 16));
}

std::int32_t BoneFrames::parent_callback(void* user, const char* id, float out[16]) noexcept {
    return user ? static_cast<BoneFrames*>(user)->tail_for(id, out) : -1;
}

std::int32_t BoneFrames::tail_for(const char* id, float out[16]) noexcept {
    try {
        if (!id || !out) return -1;
        if (!model) {
            error = "the model is not available for a bone parent";
            return -1;
        }
        const auto found = by_id.find(id);
        if (found == by_id.end()) return -1;
        const std::int32_t i = found->second;
        Matrix external;  // JOML's identity, including its property bits
        const std::int32_t r = root[static_cast<std::size_t>(i)];
        const Bone& root_bone = bones[static_cast<std::size_t>(r)];
        if (!blank(root_bone.parent) && !by_id.contains(root_bone.parent) && resolving.insert(root_bone.id).second) {
            struct Guard {
                std::unordered_set<std::string>& set;
                const std::string& id;
                ~Guard() { set.erase(id); }
            } guard{resolving, root_bone.id};
            std::int32_t place = -1;
            for (std::int32_t p = 0; p < med_part_count(model); ++p) {
                med_part part{};
                if (med_part_at(model, p, &part) != MED_OK) {
                    error = med_last_error();
                    return -1;
                }
                if (text(part.id) == root_bone.parent) {
                    place = p;
                    break;
                }
            }
            if (place >= 0) {
                float matrix[16];
                const std::int32_t known = med_part_world(model, place, matrix);
                if (known < 0) {
                    error = med_last_error();
                    if (error.empty()) error = "could not read a part's world matrix";
                    return -1;
                }
                external = Matrix::of(matrix, known);
            }
        }
        const Matrix result = external * tail[static_cast<std::size_t>(i)];
        std::memcpy(out, result.m, sizeof result.m);
        return 0;  // unknown properties are always safe for the native parent callback
    } catch (const std::exception& e) {
        error = e.what();
        return -1;
    } catch (...) {
        error = "could not resolve a bone parent";
        return -1;
    }
}

std::string random_id() {
    std::random_device rd;
    std::mt19937_64 rng((static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd()));
    std::array<std::uint8_t, 16> bytes{};
    for (std::uint8_t& b : bytes) b = static_cast<std::uint8_t>(rng());
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0fU) | 0x40U);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3fU) | 0x80U);
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(hex[bytes[i] >> 4]);
        out.push_back(hex[bytes[i] & 0x0fU]);
    }
    return out;
}

namespace {

struct SavedPart {
    std::string id, name, parent, bone;
    bool has_name = true, has_parent = false, has_bone = false;
    bool visible = true, locked = false;
    std::array<float, 12> transform{0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1};
    std::vector<float> positions, uvs;
    std::vector<std::int32_t> indices, faces;
    bool has_uvs = false, has_faces = false;
    std::int32_t vertex_count = 0, index_count = 0, face_count = 0;

    med_part descriptor() const {
        med_part p{};
        p.id = id.c_str();
        p.name = has_name ? name.c_str() : nullptr;
        p.parent = has_parent ? parent.c_str() : nullptr;
        p.bone = has_bone ? bone.c_str() : nullptr;
        std::copy_n(transform.begin(), 3, p.origin);
        std::copy_n(transform.begin() + 3, 3, p.position);
        std::copy_n(transform.begin() + 6, 3, p.rotation);
        std::copy_n(transform.begin() + 9, 3, p.scale);
        p.visible = visible ? 1 : 0;
        p.locked = locked ? 1 : 0;
        return p;
    }
    med_geometry geometry() const {
        static constexpr float no_floats[3] = {};
        static constexpr std::int32_t no_ints[3] = {};
        med_geometry g{};
        g.positions = positions.empty() ? no_floats : positions.data();
        g.uvs = has_uvs ? (uvs.empty() ? no_floats : uvs.data()) : nullptr;
        g.indices = indices.empty() ? no_ints : indices.data();
        g.triangle_faces = has_faces ? (faces.empty() ? no_ints : faces.data()) : nullptr;
        g.vertex_count = vertex_count;
        g.index_count = index_count;
        g.triangle_count = has_faces ? static_cast<std::int32_t>(faces.size()) : 0;
        g.face_count = face_count;
        return g;
    }
};

bool valid_spans(const co_part& entry, std::size_t vertex_total, const std::vector<std::int32_t>& indices) {
    const std::int64_t vertex_end = static_cast<std::int64_t>(entry.vertex_start) + entry.vertex_count;
    if (entry.vertex_start < 0 || entry.vertex_count < 0 || vertex_end > static_cast<std::int64_t>(vertex_total)) return false;
    const std::int64_t index_end = static_cast<std::int64_t>(entry.index_start) + entry.index_count;
    if (entry.index_start < 0 || entry.index_count < 0 || index_end > static_cast<std::int64_t>(indices.size())) return false;
    for (std::int64_t i = entry.index_start; i < index_end; ++i) {
        const std::int32_t vertex = indices[static_cast<std::size_t>(i)];
        if (vertex < entry.vertex_start || static_cast<std::int64_t>(vertex) >= vertex_end) return false;
    }
    return true;
}

std::int32_t part_by_id(med_model* model, std::string_view id) {
    for (std::int32_t i = 0; i < med_part_count(model); ++i) {
        med_part p{};
        med_ok(med_part_at(model, i, &p));
        if (text(p.id) == id) return i;
    }
    return -1;
}

}  // namespace
namespace {

struct RestoreResult {
    std::map<std::int32_t, std::int32_t> face_ids;
    std::vector<std::string> hidden;
};

RestoreResult restore_parts(MeshFile& out, const std::vector<co_part>& entries, const std::vector<co_bone>& bones,
                            const DocArray<float>& positions, const DocArray<float>& uvs,
                            const DocArray<std::int32_t>& indices, const DocArray<std::int32_t>& triangle_faces) {
    const std::map<std::string, Matrix> effective = effective_matrices(entries, bones);
    RestoreResult result;
    std::vector<SavedPart> restored;
    restored.reserve(entries.size());
    for (const co_part& entry : entries) {
        if (!valid_spans(entry, positions.values.size() / 3, indices.values)) {
            out.lost.push_back(text(entry.name));
            continue;
        }
        SavedPart s;
        s.id = text(entry.id);
        s.name = text(entry.name);
        s.has_name = entry.name != nullptr;
        s.parent = text(entry.parent_id);
        s.has_parent = entry.parent_id != nullptr;
        s.bone = text(entry.bone_id);
        s.has_bone = entry.bone_id != nullptr;
        s.visible = entry.visible != 0;
        s.locked = entry.locked != 0;
        std::copy_n(entry.origin, 3, s.transform.begin());
        std::copy_n(entry.pos, 3, s.transform.begin() + 3);
        std::copy_n(entry.rot, 3, s.transform.begin() + 6);
        std::copy_n(entry.scale, 3, s.transform.begin() + 9);
        s.vertex_count = entry.vertex_count;
        s.index_count = entry.index_count;
        s.face_count = entry.face_count;
        const std::int64_t vs = entry.vertex_start, vc = entry.vertex_count;
        s.positions.assign(positions.values.begin() + static_cast<std::ptrdiff_t>(vs * 3),
                           positions.values.begin() + static_cast<std::ptrdiff_t>((vs + vc) * 3));
        s.has_uvs = uvs.present;
        if (s.has_uvs) {
            const std::int64_t uv_end = (vs + vc) * 2;
            if (uv_end > static_cast<std::int64_t>(uvs.values.size()))
                throw std::runtime_error("a part's texture coordinates do not fit its vertex span");
            s.uvs.assign(uvs.values.begin() + static_cast<std::ptrdiff_t>(vs * 2),
                         uvs.values.begin() + static_cast<std::ptrdiff_t>(uv_end));
        }
        const std::int64_t is = entry.index_start, ic = entry.index_count;
        s.indices.assign(indices.values.begin() + static_cast<std::ptrdiff_t>(is),
                         indices.values.begin() + static_cast<std::ptrdiff_t>(is + ic));
        for (std::int32_t& index : s.indices) index = java_sub(index, entry.vertex_start);
        s.has_faces = triangle_faces.present;
        if (s.has_faces) {
            const std::int64_t first = entry.index_start / 3, count = entry.index_count / 3;
            if (first + count > static_cast<std::int64_t>(triangle_faces.values.size()))
                throw std::runtime_error("a part's triangle face ids do not fit its index span");
            s.faces.resize(static_cast<std::size_t>(count));
            for (std::int64_t i = 0; i < count; ++i)
                s.faces[static_cast<std::size_t>(i)] = java_sub(triangle_faces.values[static_cast<std::size_t>(first + i)], entry.face_start);
        }
        const auto found = effective.find(s.id);
        const Matrix world = found != effective.end() ? found->second : placement_matrix(entry);
        if (!world.is_identity()) {
            const Matrix inverse = world.inverse();
            for (std::size_t i = 0; i < s.positions.size() / 3; ++i) {
                const std::array<float, 4> v = transform4(inverse, {s.positions[i * 3], s.positions[i * 3 + 1], s.positions[i * 3 + 2], 1.0f});
                s.positions[i * 3] = v[0];
                s.positions[i * 3 + 1] = v[1];
                s.positions[i * 3 + 2] = v[2];
            }
        }
        restored.push_back(std::move(s));
    }
    // All show at first, or the faces of hidden parts would not keep the UVs of the file. read_mesh hides them after the textures.
    for (SavedPart& s : restored) {
        if (!s.visible) result.hidden.push_back(s.id);
        s.visible = true;
    }
    std::vector<med_part> descriptors;
    std::vector<med_geometry> geometries;
    descriptors.reserve(restored.size());
    geometries.reserve(restored.size());
    for (const SavedPart& s : restored) {
        descriptors.push_back(s.descriptor());
        geometries.push_back(s.geometry());
    }
    med_change change{};
    med_ok(med_parts_replace(out.model.get(), descriptors.empty() ? nullptr : descriptors.data(),
                             geometries.empty() ? nullptr : geometries.data(), static_cast<std::int32_t>(descriptors.size()), &change));
    check_bones(out.bones);
    for (const co_part& entry : entries) {
        const std::int32_t place = part_by_id(out.model.get(), text(entry.id));
        if (place < 0) continue;
        med_part live{};
        med_ok(med_part_at(out.model.get(), place, &live));
        for (std::int32_t local = 0; local < entry.face_count; ++local)
            result.face_ids[java_add(entry.face_start, local)] = java_add(live.face_start, local);
    }
    return result;
}

}  // namespace
namespace {

void add_single_part(MeshFile& out, const DocArray<float>& positions, const DocArray<float>& uvs,
                     const DocArray<std::int32_t>& indices, const DocArray<std::int32_t>& triangle_faces,
                     const std::string& id) {
    SavedPart s;
    s.id = id;
    s.name = out.name;
    s.positions = positions.values;
    s.uvs = uvs.values;
    s.has_uvs = uvs.present;
    s.indices = indices.values;
    s.faces = triangle_faces.values;
    s.has_faces = triangle_faces.present;
    s.vertex_count = static_cast<std::int32_t>(positions.values.size() / 3);
    s.index_count = static_cast<std::int32_t>(indices.values.size());
    if (s.has_uvs && uvs.values.size() < static_cast<std::size_t>(s.vertex_count) * 2)
        throw std::runtime_error("the model's texture coordinates do not fit its vertices");
    if (s.has_faces) {
        for (const std::int32_t face : s.faces) s.face_count = std::max(s.face_count, java_add(face, 1));
    }
    const med_part part = s.descriptor();
    const med_geometry geometry = s.geometry();
    med_change change{};
    med_nonnegative(med_part_add(out.model.get(), &part, &geometry, &change));
    check_bones(out.bones);
}

std::shared_ptr<const MeshPicture> read_picture(const co_doc* doc, const co_material& material) {
    if (!material.texture_file) return nullptr;  // OMO null means no image, not the conventional name
    const std::string file(material.texture_file);
    const std::int32_t entry = co_doc_entry_find(doc, CO_ENTRIES_IMAGES, file.c_str());
    if (entry < 0) return nullptr;
    const std::uint8_t* data = nullptr;
    std::int64_t size = 0;
    co_ok(co_doc_entry_get(doc, CO_ENTRIES_IMAGES, entry, nullptr, &data, &size));
    if (size > 0 && !data) co_fail();
    cenda::omformat::RgbaImage image;
    if (!decode_image({reinterpret_cast<const std::byte*>(data), static_cast<std::size_t>(size)}, image)) return nullptr;
    auto picture = std::make_shared<MeshPicture>();
    picture->png = bytes_of(data, size);
    picture->image = std::move(image);
    return picture;
}

std::int32_t layer_of(const char* layer) {
    if (!layer) return 0;
    const std::string_view name(layer);
    if (name == "CUTOUT") return 1;
    if (name == "TRANSLUCENT") return 2;
    return 0;
}

void restore_textures(MeshFile& out, const std::vector<co_material>& materials,
                      const std::vector<co_face_mapping>& mappings, const RestoreResult* restored, bool restore_mappings) {
    for (const co_material& material : materials) {
        const std::string name = text(material.name);
        med_material m{};
        m.id = material.material_id;
        m.name = name.c_str();
        m.layer = layer_of(material.render_layer);
        m.emissive = material.emissive != 0 ? 1 : 0;
        m.tint = static_cast<std::uint32_t>(material.tint_color);
        m.has_base = material.has_base_color != 0 ? 1 : 0;
        if (m.has_base) std::copy_n(material.base_color, 4, m.base);
        med_ok(med_set_material(out.model.get(), &m));
        if (auto picture = read_picture(out.read.get(), material)) out.pictures[material.material_id] = std::move(picture);
    }
    if (!restore_mappings) return;  // the legacy cube has no saved face-id mapping to apply
    std::vector<co_face_mapping> live;
    live.reserve(mappings.size());
    for (co_face_mapping mapping : mappings) {
        if (restored) {
            const auto found = restored->face_ids.find(mapping.face_id);
            if (found == restored->face_ids.end()) continue;
            mapping.face_id = found->second;
        }
        live.push_back(mapping);
    }
    std::vector<std::int32_t> flags(live.size(), 0);
    med_ok(med_map_faces(out.model.get(), live.empty() ? nullptr : live.data(), live.empty() ? nullptr : flags.data(),
                         static_cast<std::int32_t>(live.size())));
    if (!mappings.empty()) med_nonnegative(med_adopt_authored_uvs(out.model.get(), 2.5e-4f));
}

}  // namespace

MeshFile read_mesh(std::string_view omo, const NewId& new_id) {
    Doc doc(co_doc_read(reinterpret_cast<const std::uint8_t*>(omo.data()), static_cast<std::int64_t>(omo.size()), nullptr));
    if (!doc) throw std::runtime_error(co_last_error());
    MeshFile out;
    out.read = std::move(doc);
    out.name = text(co_doc_get_string(out.read.get(), CO_FIELD_OBJECT_NAME));
    co_ok(co_doc_model_transform_get(out.read.get(), out.placed.data()));
    const std::uint8_t* texture = nullptr;
    const std::int64_t texture_size = co_doc_texture(out.read.get(), &texture);
    if (texture_size < 0) co_fail();
    out.own_texture = std::make_shared<const std::string>(bytes_of(texture, texture_size));

    const DocArray<float> positions = doc_array<float>(out.read.get(), CO_MESH_VERTICES);
    const DocArray<float> uvs = doc_array<float>(out.read.get(), CO_MESH_TEX_COORDS);
    const DocArray<std::int32_t> indices = doc_array<std::int32_t>(out.read.get(), CO_MESH_INDICES);
    const DocArray<std::int32_t> triangle_faces = doc_array<std::int32_t>(out.read.get(), CO_MESH_TRIANGLE_FACE_IDS);
    const std::vector<co_part> parts = records<co_part>(out.read.get(), co_doc_parts_get);
    const std::vector<co_bone> bones = records<co_bone>(out.read.get(), co_doc_bones_get);
    const std::vector<co_material> materials = records<co_material>(out.read.get(), co_doc_materials_get);
    const std::vector<co_face_mapping> mappings = records<co_face_mapping>(out.read.get(), co_doc_face_mappings_get);
    const bool legacy = positions.values.empty() || indices.values.empty();

    out.bones = std::make_shared<BoneFrames>(bones);
    out.model.reset(med_create(0));
    if (!out.model) med_fail();
    out.bones->model = out.model.get();
    med_set_parents(out.model.get(), &BoneFrames::parent_callback, out.bones.get());
    med_defer_begin(out.model.get());
    bool deferred = true;
    try {
        RestoreResult restored;
        const RestoreResult* restored_ptr = nullptr;
        if (legacy) {
            co_geometry geometry{};
            co_ok(co_doc_geometry_get(out.read.get(), &geometry));
            const float size[3] = {static_cast<float>(geometry.width) / 16.0f, static_cast<float>(geometry.height) / 16.0f,
                                   static_cast<float>(geometry.depth) / 16.0f};
            const std::string id = new_id();
            med_geometry shape{};
            med_ok(med_shape(MED_CUBE, size, &shape));
            med_part part{};
            part.id = id.c_str();
            part.name = out.name.c_str();
            std::ranges::fill(part.scale, 1.0f);
            part.visible = 1;
            med_change change{};
            med_nonnegative(med_part_add(out.model.get(), &part, &shape, &change));
        } else if (!parts.empty()) {
            restored = restore_parts(out, parts, bones, positions, uvs, indices, triangle_faces);
            restored_ptr = &restored;
        } else {
            add_single_part(out, positions, uvs, indices, triangle_faces, new_id());
        }
        restore_textures(out, materials, mappings, restored_ptr, !legacy);
        for (const std::string& id : restored.hidden) {
            med_change hiding{};
            med_ok(med_part_show(out.model.get(), part_by_id(out.model.get(), id), 0, &hiding));
        }
        med_change change{};
        med_ok(med_derive(out.model.get(), &change));
        const std::int32_t rc = med_defer_end(out.model.get(), &change);
        deferred = false;
        med_ok(rc);
    } catch (...) {
        if (deferred) {
            med_change ignored{};
            med_ok(med_defer_end(out.model.get(), &ignored));
            check_bones(out.bones);
        }
        throw;
    }
    check_bones(out.bones);
    med_change shading_change{};
    med_ok(med_shading_load(out.model.get(), out.read.get(), 0, &shading_change));
    check_bones(out.bones);
    return out;
}
namespace {

struct PartInfo {
    std::string id, name, parent, bone;
    bool has_name = true, has_parent = false, has_bone = false;
    std::array<float, 12> transform{0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1};
    bool visible = true, locked = false, has_range = false;
    std::int32_t vertex_start = 0, vertex_count = 0, index_start = 0, index_count = 0;
    std::int32_t face_start = 0, face_count = 0;
};

PartInfo part_info(const med_part& p) {
    PartInfo out;
    out.id = text(p.id);
    out.name = text(p.name);
    out.has_name = p.name != nullptr;
    out.parent = text(p.parent);
    out.has_parent = p.parent != nullptr;
    out.bone = text(p.bone);
    out.has_bone = p.bone != nullptr;
    std::copy_n(p.origin, 3, out.transform.begin());
    std::copy_n(p.position, 3, out.transform.begin() + 3);
    std::copy_n(p.rotation, 3, out.transform.begin() + 6);
    std::copy_n(p.scale, 3, out.transform.begin() + 9);
    out.visible = p.visible != 0;
    out.locked = p.locked != 0;
    out.has_range = p.has_range != 0;
    out.vertex_start = p.vertex_start;
    out.vertex_count = p.vertex_count;
    out.index_start = p.index_start;
    out.index_count = p.index_count;
    out.face_start = p.face_start;
    out.face_count = p.face_count;
    return out;
}

std::vector<PartInfo> part_infos(med_model* model) {
    std::vector<PartInfo> out;
    const std::int32_t count = med_part_count(model);
    out.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i) {
        med_part p{};
        med_ok(med_part_at(model, i, &p));
        out.push_back(part_info(p));
    }
    return out;
}

template <typename T>
struct ArrayView {
    std::span<const T> values{};
    bool present = false;
};
template <typename T>
ArrayView<T> mesh_array(const co_mesh* mesh, std::int32_t which) {
    const void* data = nullptr;
    const std::int64_t n = mesh ? co_mesh_array(mesh, which, &data) : -1;
    ArrayView<T> out;
    out.present = n >= 0;
    if (n > 0 && data) out.values = {static_cast<const T*>(data), static_cast<std::size_t>(n)};
    return out;
}

struct MeshView {
    ArrayView<float> positions, uvs;
    ArrayView<std::int32_t> indices, triangle_faces, corner_faces, face_ids;
    std::size_t corner_count() const {
        return corner_faces.present ? corner_faces.values.size() : positions.values.size() / 3;
    }
};
MeshView mesh_view(const co_mesh* mesh) {
    return {mesh_array<float>(mesh, CO_MESH_A_CORNER_POSITIONS), mesh_array<float>(mesh, CO_MESH_A_CORNER_UVS),
            mesh_array<std::int32_t>(mesh, CO_MESH_A_TRI_INDICES), mesh_array<std::int32_t>(mesh, CO_MESH_A_TRI_FACE_IDS),
            mesh_array<std::int32_t>(mesh, CO_MESH_A_CORNER_FACES), mesh_array<std::int32_t>(mesh, CO_MESH_A_FACE_IDS)};
}

std::vector<std::array<std::int32_t, 4>> compute_spans(const std::vector<PartInfo>& parts, const MeshView& mesh) {
    std::vector<std::array<std::int32_t, 4>> spans(parts.size());
    if (!mesh.triangle_faces.present || !mesh.indices.present) {
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (!parts[i].has_range) continue;
            spans[i] = {parts[i].vertex_start, parts[i].vertex_count, parts[i].index_start, parts[i].index_count};
        }
        return spans;
    }
    const std::size_t triangles = std::min(mesh.triangle_faces.values.size(), mesh.indices.values.size() / 3);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const PartInfo& part = parts[i];
        if (!part.has_range || part.face_count == 0) continue;
        const std::int32_t face_end = java_add(part.face_start, part.face_count);
        std::int32_t first = -1, last = -1, low = std::numeric_limits<std::int32_t>::max(), high = -1;
        for (std::size_t tri = 0; tri < triangles; ++tri) {
            const std::int32_t face = mesh.triangle_faces.values[tri];
            if (face < part.face_start || face >= face_end) continue;
            if (first < 0) first = static_cast<std::int32_t>(tri);
            last = static_cast<std::int32_t>(tri);
            for (int c = 0; c < 3; ++c) {
                const std::int32_t vertex = mesh.indices.values[tri * 3 + static_cast<std::size_t>(c)];
                low = std::min(low, vertex);
                high = std::max(high, vertex);
            }
        }
        if (first < 0) continue;
        spans[i] = {low, java_add(java_sub(high, low), 1), java_mul(first, 3),
                    java_mul(java_add(java_sub(last, first), 1), 3)};
    }
    return spans;
}

bool has_nondefault_transform(const std::vector<PartInfo>& parts) {
    for (const PartInfo& part : parts) {
        if (part.has_parent || part.has_bone) return true;
        for (int i = 0; i < 9; ++i)
            if (!java_float_equal(part.transform[static_cast<std::size_t>(i)], 0.0f)) return true;
        for (int i = 9; i < 12; ++i)
            if (!java_float_equal(part.transform[static_cast<std::size_t>(i)], 1.0f)) return true;
    }
    return false;
}

struct SkinData {
    std::vector<std::string> joint_ids, part_ids;
    std::vector<std::int32_t> part_rows, row_vertices, row_influences, joints;
    std::vector<float> weights;

    bool has_weight_for(std::string_view id) const {
        for (std::size_t p = 0; p < part_ids.size(); ++p) {
            if (part_ids[p] != id) continue;
            for (std::int32_t r = part_rows[p]; r < part_rows[p + 1]; ++r)
                if (row_influences[static_cast<std::size_t>(r) + 1] > row_influences[static_cast<std::size_t>(r)]) return true;
        }
        return false;
    }
};

void check_offsets(const std::vector<std::int32_t>& offsets, std::size_t count, std::size_t limit) {
    if (offsets.size() != count + 1 || offsets.front() != 0 || offsets.back() > static_cast<std::int32_t>(limit))
        throw std::runtime_error("invalid model vertex-data offsets");
    for (std::size_t i = 0; i < count; ++i)
        if (offsets[i + 1] < offsets[i]) throw std::runtime_error("decreasing model vertex-data offsets");
}

SkinData read_skin(const co_doc* doc) {
    std::int32_t joint_count = 0, part_count = 0, row_count = 0, influence_count = 0;
    co_ok(co_doc_skin_counts(doc, &joint_count, &part_count, &row_count, &influence_count));
    SkinData out;
    out.joint_ids.resize(static_cast<std::size_t>(joint_count));
    out.part_ids.resize(static_cast<std::size_t>(part_count));
    out.part_rows.resize(static_cast<std::size_t>(part_count) + 1);
    out.row_vertices.resize(static_cast<std::size_t>(row_count));
    out.row_influences.resize(static_cast<std::size_t>(row_count) + 1);
    out.joints.resize(static_cast<std::size_t>(influence_count));
    out.weights.resize(static_cast<std::size_t>(influence_count));
    std::vector<const char*> joint_ptrs(static_cast<std::size_t>(joint_count)), part_ptrs(static_cast<std::size_t>(part_count));
    co_ok(co_doc_skin_get(doc, joint_ptrs.data(), part_ptrs.data(), out.part_rows.data(), out.row_vertices.data(),
                          out.row_influences.data(), out.joints.data(), out.weights.data()));
    for (std::size_t i = 0; i < joint_ptrs.size(); ++i) out.joint_ids[i] = text(joint_ptrs[i]);
    for (std::size_t i = 0; i < part_ptrs.size(); ++i) out.part_ids[i] = text(part_ptrs[i]);
    check_offsets(out.part_rows, static_cast<std::size_t>(part_count), static_cast<std::size_t>(row_count));
    check_offsets(out.row_influences, static_cast<std::size_t>(row_count), static_cast<std::size_t>(influence_count));
    if (out.part_rows.back() != row_count || out.row_influences.back() != influence_count)
        throw std::runtime_error("invalid model skin offsets");
    return out;
}

struct GroupPartData {
    std::string part_id;
    std::int32_t first = 0, last = 0;
};
struct GroupData {
    std::string name;
    std::vector<GroupPartData> parts;
};
struct GroupDataSet {
    std::vector<GroupData> groups;
    std::vector<std::int32_t> vertices;
    std::vector<float> weights;
};

GroupDataSet read_groups(const co_doc* doc) {
    std::int32_t group_count = 0, part_count = 0, row_count = 0;
    co_ok(co_doc_vertex_group_counts(doc, &group_count, &part_count, &row_count));
    std::vector<const char*> names(static_cast<std::size_t>(group_count)), part_ptrs(static_cast<std::size_t>(part_count));
    std::vector<std::int32_t> group_parts(static_cast<std::size_t>(group_count) + 1), part_rows(static_cast<std::size_t>(part_count) + 1);
    std::vector<std::int32_t> vertices(static_cast<std::size_t>(row_count));
    std::vector<float> weights(static_cast<std::size_t>(row_count));
    co_ok(co_doc_vertex_groups_get(doc, names.data(), group_parts.data(), part_ptrs.data(), part_rows.data(), vertices.data(), weights.data()));
    check_offsets(group_parts, static_cast<std::size_t>(group_count), static_cast<std::size_t>(part_count));
    check_offsets(part_rows, static_cast<std::size_t>(part_count), static_cast<std::size_t>(row_count));
    if (group_parts.back() != part_count || part_rows.back() != row_count) throw std::runtime_error("invalid vertex-group offsets");
    GroupDataSet out;
    out.groups.reserve(static_cast<std::size_t>(group_count));
    for (std::int32_t g = 0; g < group_count; ++g) {
        GroupData group;
        group.name = text(names[static_cast<std::size_t>(g)]);
        for (std::int32_t p = group_parts[static_cast<std::size_t>(g)]; p < group_parts[static_cast<std::size_t>(g) + 1]; ++p) {
            GroupPartData part;
            part.part_id = text(part_ptrs[static_cast<std::size_t>(p)]);
            part.first = part_rows[static_cast<std::size_t>(p)];
            part.last = part_rows[static_cast<std::size_t>(p) + 1];
            group.parts.push_back(std::move(part));
        }
        out.groups.push_back(std::move(group));
    }
    out.vertices = std::move(vertices);
    out.weights = std::move(weights);
    return out;
}

struct MorphPartData {
    std::string part_id;
    std::int32_t flags = 0, first = 0, last = 0;
};
struct MorphData {
    std::string name;
    std::array<float, 3> params{};
    std::vector<MorphPartData> parts;
};
struct MorphDataSet {
    std::vector<MorphData> morphs;
    std::vector<std::int32_t> vertices;
    std::vector<float> deltas, normals;
};

MorphDataSet read_morphs(const co_doc* doc) {
    std::int32_t morph_count = 0, part_count = 0, row_count = 0;
    co_ok(co_doc_morph_counts(doc, &morph_count, &part_count, &row_count));
    std::vector<const char*> names(static_cast<std::size_t>(morph_count)), part_ptrs(static_cast<std::size_t>(part_count));
    std::vector<float> params(static_cast<std::size_t>(morph_count) * 3);
    std::vector<std::int32_t> morph_parts(static_cast<std::size_t>(morph_count) + 1), part_flags(static_cast<std::size_t>(part_count));
    std::vector<std::int32_t> part_rows(static_cast<std::size_t>(part_count) + 1), vertices(static_cast<std::size_t>(row_count));
    std::vector<float> deltas(static_cast<std::size_t>(row_count) * 3), normals(static_cast<std::size_t>(row_count) * 3);
    co_ok(co_doc_morphs_get(doc, names.data(), params.data(), morph_parts.data(), part_ptrs.data(), part_flags.data(), part_rows.data(),
                            vertices.data(), deltas.data(), normals.data()));
    check_offsets(morph_parts, static_cast<std::size_t>(morph_count), static_cast<std::size_t>(part_count));
    check_offsets(part_rows, static_cast<std::size_t>(part_count), static_cast<std::size_t>(row_count));
    if (morph_parts.back() != part_count || part_rows.back() != row_count) throw std::runtime_error("invalid morph offsets");
    MorphDataSet out;
    out.morphs.reserve(static_cast<std::size_t>(morph_count));
    for (std::int32_t m = 0; m < morph_count; ++m) {
        MorphData morph;
        morph.name = text(names[static_cast<std::size_t>(m)]);
        std::copy_n(params.data() + static_cast<std::size_t>(m) * 3, 3, morph.params.begin());
        for (std::int32_t p = morph_parts[static_cast<std::size_t>(m)]; p < morph_parts[static_cast<std::size_t>(m) + 1]; ++p) {
            MorphPartData part;
            part.part_id = text(part_ptrs[static_cast<std::size_t>(p)]);
            part.flags = part_flags[static_cast<std::size_t>(p)];
            part.first = part_rows[static_cast<std::size_t>(p)];
            part.last = part_rows[static_cast<std::size_t>(p) + 1];
            morph.parts.push_back(std::move(part));
        }
        out.morphs.push_back(std::move(morph));
    }
    out.vertices = std::move(vertices);
    out.deltas = std::move(deltas);
    out.normals = std::move(normals);
    return out;
}

struct WrittenPart {
    PartInfo info;
    std::array<std::int32_t, 4> span{};
    std::int32_t index = 0;
};
struct RemapInfo {
    std::int32_t geometry_vertices = 0;
    std::vector<med_grown> grown;
};
using RowPairs = std::vector<std::pair<std::int32_t, std::int32_t>>;  // written local, source local

std::vector<RowPairs> make_remaps(med_model* model, const std::vector<WrittenPart>& written,
                                  const std::vector<PartInfo>& current, const MeshView& mesh) {
    const std::int32_t source_count = med_corner_sources(model);
    med_nonnegative(source_count);
    const std::int32_t* source_data = nullptr;
    const std::int64_t result_count = med_results(model, &source_data);
    if (result_count < 0) med_fail();
    if (result_count > 0 && !source_data) med_fail();
    std::vector<std::int32_t> sources;
    if (source_count > 0 && source_data) {
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(source_count), static_cast<std::size_t>(result_count));
        sources.assign(source_data, source_data + n);
    }
    const std::size_t corners = mesh.corner_count();
    std::vector<std::int32_t> corner_part(corners, -1);
    for (std::size_t c = 0; c < corners; ++c) {
        if (c >= mesh.corner_faces.values.size()) continue;
        const std::int32_t slot = mesh.corner_faces.values[c];
        if (slot < 0 || static_cast<std::size_t>(slot) >= mesh.face_ids.values.size()) continue;
        const std::int32_t face = mesh.face_ids.values[static_cast<std::size_t>(slot)];
        for (std::size_t i = 0; i < current.size(); ++i) {
            const PartInfo& part = current[i];
            if (!part.has_range) continue;
            const std::int32_t end = java_add(part.face_start, part.face_count);
            if (face >= part.face_start && face < end) {
                corner_part[c] = static_cast<std::int32_t>(i);
                break;
            }
        }
    }
    std::vector<RemapInfo> infos(written.size());
    for (std::size_t i = 0; i < written.size(); ++i) {
        med_geometry geometry{};
        med_ok(med_part_geometry(model, written[i].index, &geometry));
        infos[i].geometry_vertices = geometry.vertex_count;
        const med_grown* grown = nullptr;
        const std::int32_t count = med_part_grown(model, written[i].index, &grown);
        med_nonnegative(count);
        if (count > 0 && !grown) med_fail();
        if (count > 0) infos[i].grown.assign(grown, grown + count);
        if (infos[i].grown.size() > static_cast<std::size_t>(infos[i].geometry_vertices))
            throw std::runtime_error("a part's grown-vertex records are inconsistent");
    }
    std::vector<RowPairs> out(written.size());
    for (std::size_t i = 0; i < written.size(); ++i) {
        const WrittenPart& wp = written[i];
        const PartInfo& part = current[static_cast<std::size_t>(wp.index)];
        const RemapInfo& info = infos[i];
        if (wp.span[1] <= 0 || info.geometry_vertices <= 0) continue;
        const std::int32_t first_grown = java_sub(info.geometry_vertices, static_cast<std::int32_t>(info.grown.size()));
        for (std::int32_t local = 0; local < wp.span[1]; ++local) {
            const std::int32_t c = java_add(wp.span[0], local);
            if (c < 0 || static_cast<std::size_t>(c) >= corners || static_cast<std::size_t>(c) >= sources.size()) continue;
            if (corner_part[static_cast<std::size_t>(c)] != wp.index) continue;
            const std::int32_t source = sources[static_cast<std::size_t>(c)];
            const std::int64_t source_end = static_cast<std::int64_t>(part.vertex_start) + part.vertex_count;
            if (source < part.vertex_start || static_cast<std::int64_t>(source) >= source_end) continue;
            std::int32_t s = java_sub(source, part.vertex_start);
            if (s < 0 || s >= info.geometry_vertices) continue;
            bool usable = true;
            std::int32_t steps = 0;
            while (s >= first_grown && s < info.geometry_vertices) {
                if (steps++ > static_cast<std::int32_t>(info.grown.size())) {
                    usable = false;
                    break;
                }
                const med_grown& grown = info.grown[static_cast<std::size_t>(s - first_grown)];
                const std::int32_t next = grown.t < 0.5f ? grown.a : grown.b;
                if (next < 0 || next >= info.geometry_vertices || next == s) {
                    usable = false;
                    break;
                }
                s = next;
            }
            if (usable) out[i].push_back({local, s});
        }
    }
    return out;
}

void clear_skin(co_doc* doc) {
    co_ok(co_doc_skin_set(doc, 0, nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr));
}

struct SoupRow {
    std::vector<std::int32_t> joints;
    std::vector<float> weights;
};
struct SoupPart {
    std::string id;
    std::map<std::int32_t, SoupRow> rows;
};
struct SkinSoup {
    std::vector<std::string> joint_ids;
    std::vector<SoupPart> parts;
};

SkinSoup make_skin_soup(const SkinData& skin, const std::vector<PartInfo>& current,
                        const std::unordered_set<std::string>& live) {
    std::unordered_map<std::string, std::int32_t> vertex_counts;
    for (const PartInfo& part : current) vertex_counts[part.id] = part.vertex_count;
    std::vector<SoupPart> raw_parts;
    std::unordered_map<std::string, std::size_t> places;
    for (std::size_t p = 0; p < skin.part_ids.size(); ++p) {
        const auto count = vertex_counts.find(skin.part_ids[p]);
        if (count == vertex_counts.end() || count->second <= 0) continue;
        auto [place, inserted] = places.try_emplace(skin.part_ids[p], raw_parts.size());
        if (inserted) raw_parts.push_back(SoupPart{skin.part_ids[p], {}});
        SoupPart& part = raw_parts[place->second];
        part.rows.clear();  // LinkedHashMap.put replaces a duplicate part without moving it
        for (std::int32_t r = skin.part_rows[p]; r < skin.part_rows[p + 1]; ++r) {
            const std::int32_t local = skin.row_vertices[static_cast<std::size_t>(r)];
            if (local < 0 || local >= count->second) continue;
            SoupRow row;
            for (std::int32_t k = skin.row_influences[static_cast<std::size_t>(r)];
                 k < skin.row_influences[static_cast<std::size_t>(r) + 1]; ++k) {
                row.joints.push_back(skin.joints[static_cast<std::size_t>(k)]);
                row.weights.push_back(skin.weights[static_cast<std::size_t>(k)]);
            }
            part.rows[local] = std::move(row);
        }
    }
    SkinSoup out;
    std::unordered_map<std::string, std::int32_t> remap;
    for (SoupPart& raw_part : raw_parts) {
        SoupPart part;
        part.id = raw_part.id;
        for (auto& [local, raw] : raw_part.rows) {
            SoupRow row;
            for (std::size_t k = 0; k < raw.joints.size(); ++k) {
                const std::int32_t reg = raw.joints[k];
                if (reg < 0 || static_cast<std::size_t>(reg) >= skin.joint_ids.size()) continue;
                const std::string& id = skin.joint_ids[static_cast<std::size_t>(reg)];
                if (!live.contains(id)) continue;
                auto [it, inserted] = remap.try_emplace(id, static_cast<std::int32_t>(out.joint_ids.size()));
                if (inserted) out.joint_ids.push_back(id);
                row.joints.push_back(it->second);
                row.weights.push_back(raw.weights[k]);
            }
            if (!row.joints.empty()) part.rows.emplace(local, std::move(row));
        }
        if (!part.rows.empty()) out.parts.push_back(std::move(part));
    }
    return out;
}

struct SkinOutRow {
    std::int32_t local = 0;
    std::vector<std::int32_t> joints;
    std::vector<float> weights;
};
struct SkinOutPart {
    std::string id;
    std::vector<SkinOutRow> rows;
};

void write_skin(co_doc* doc, const MeshFile& file, const SkinData& skin, const std::vector<WrittenPart>& written,
                const std::vector<RowPairs>& remaps, const std::vector<PartInfo>& current) {
    if (written.empty() || skin.part_ids.empty()) {
        clear_skin(doc);
        return;
    }
    std::unordered_set<std::string> live;
    for (const PartInfo& part : current) live.insert(part.id);
    if (file.bones)
        for (const BoneFrames::Bone& bone : file.bones->bones) live.insert(bone.id);
    const SkinSoup soup = make_skin_soup(skin, current, live);
    std::vector<SkinOutPart> out_parts;
    for (std::size_t i = 0; i < written.size(); ++i) {
        const SoupPart* source = nullptr;
        for (const SoupPart& part : soup.parts)
            if (part.id == written[i].info.id) source = &part;
        if (!source) continue;
        SkinOutPart out;
        out.id = written[i].info.id;
        for (const auto& [local, source_local] : remaps[i]) {
            const auto row = source->rows.find(source_local);
            if (row == source->rows.end()) continue;
            out.rows.push_back({local, row->second.joints, row->second.weights});
        }
        if (!out.rows.empty()) out_parts.push_back(std::move(out));
    }
    if (out_parts.empty()) {
        clear_skin(doc);
        return;
    }
    std::vector<const char*> joint_ptrs, part_ptrs;
    for (const std::string& id : soup.joint_ids) joint_ptrs.push_back(id.c_str());
    std::vector<std::int32_t> part_rows{0}, row_vertices, row_influences{0}, joints;
    std::vector<float> weights;
    for (const SkinOutPart& part : out_parts) {
        part_ptrs.push_back(part.id.c_str());
        for (const SkinOutRow& row : part.rows) {
            row_vertices.push_back(row.local);
            joints.insert(joints.end(), row.joints.begin(), row.joints.end());
            weights.insert(weights.end(), row.weights.begin(), row.weights.end());
            row_influences.push_back(static_cast<std::int32_t>(joints.size()));
        }
        part_rows.push_back(static_cast<std::int32_t>(row_vertices.size()));
    }
    co_ok(co_doc_skin_set(doc, static_cast<std::int32_t>(joint_ptrs.size()), joint_ptrs.data(),
                          static_cast<std::int32_t>(part_ptrs.size()), part_ptrs.data(), part_rows.data(), row_vertices.data(),
                          row_influences.data(), joints.data(), weights.data()));
}

void clear_groups(co_doc* doc) {
    co_ok(co_doc_vertex_groups_set(doc, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr));
}

struct GroupOutPart {
    std::string id;
    std::vector<std::int32_t> vertices;
    std::vector<float> weights;
};
struct GroupOut {
    std::string name;
    std::vector<GroupOutPart> parts;
};

void write_groups(co_doc* doc, const GroupDataSet& data, const std::vector<WrittenPart>& written,
                  const std::vector<RowPairs>& remaps) {
    if (written.empty() || data.groups.empty()) {
        clear_groups(doc);
        return;
    }
    std::vector<GroupOut> out_groups;
    for (const GroupData& source_group : data.groups) {
        std::unordered_map<std::string, const GroupPartData*> by_part;
        for (const GroupPartData& part : source_group.parts) by_part[part.part_id] = &part;
        GroupOut out_group;
        out_group.name = source_group.name;
        for (std::size_t i = 0; i < written.size(); ++i) {
            const auto found = by_part.find(written[i].info.id);
            if (found == by_part.end()) continue;
            const GroupPartData& source = *found->second;
            std::unordered_map<std::int32_t, std::int32_t> row_of;
            for (std::int32_t r = source.first; r < source.last; ++r)
                row_of.try_emplace(data.vertices[static_cast<std::size_t>(r)], r);  // first row wins
            GroupOutPart out;
            out.id = written[i].info.id;
            for (const auto& [local, source_local] : remaps[i]) {
                const auto row = row_of.find(source_local);
                if (row == row_of.end()) continue;
                out.vertices.push_back(local);
                out.weights.push_back(data.weights[static_cast<std::size_t>(row->second)]);
            }
            if (!out.vertices.empty()) out_group.parts.push_back(std::move(out));
        }
        out_groups.push_back(std::move(out_group));  // an empty group keeps its slot
    }
    std::vector<const char*> names, part_ptrs;
    std::vector<std::int32_t> group_parts{0}, part_rows{0}, vertices;
    std::vector<float> weights;
    for (const GroupOut& group : out_groups) {
        names.push_back(group.name.c_str());
        for (const GroupOutPart& part : group.parts) {
            part_ptrs.push_back(part.id.c_str());
            vertices.insert(vertices.end(), part.vertices.begin(), part.vertices.end());
            weights.insert(weights.end(), part.weights.begin(), part.weights.end());
            part_rows.push_back(static_cast<std::int32_t>(vertices.size()));
        }
        group_parts.push_back(static_cast<std::int32_t>(part_ptrs.size()));
    }
    co_ok(co_doc_vertex_groups_set(doc, static_cast<std::int32_t>(names.size()), names.data(), group_parts.data(), part_ptrs.data(),
                                   part_rows.data(), vertices.data(), weights.data()));
}

void clear_morphs(co_doc* doc) {
    co_ok(co_doc_morphs_set(doc, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr));
}

struct MorphOutPart {
    std::string id;
    std::int32_t flags = 0;
    std::vector<std::int32_t> vertices;
    std::vector<std::array<float, 3>> deltas, normals;
};
struct MorphOut {
    std::string name;
    std::array<float, 3> params{};
    std::vector<MorphOutPart> parts;
};

void write_morphs(co_doc* doc, const MorphDataSet& data, const std::vector<WrittenPart>& written,
                  const std::vector<RowPairs>& remaps) {
    if (written.empty() || data.morphs.empty()) {
        clear_morphs(doc);
        return;
    }
    std::vector<MorphOut> out_morphs;
    for (const MorphData& source_morph : data.morphs) {
        std::unordered_map<std::string, const MorphPartData*> by_part;
        for (const MorphPartData& part : source_morph.parts) by_part[part.part_id] = &part;
        MorphOut out_morph;
        out_morph.name = source_morph.name;
        out_morph.params = source_morph.params;
        for (std::size_t i = 0; i < written.size(); ++i) {
            const auto found = by_part.find(written[i].info.id);
            if (found == by_part.end()) continue;
            const MorphPartData& source = *found->second;
            std::unordered_map<std::int32_t, std::int32_t> row_of;
            for (std::int32_t r = source.first; r < source.last; ++r)
                row_of.try_emplace(data.vertices[static_cast<std::size_t>(r)], r);
            MorphOutPart out;
            out.id = written[i].info.id;
            out.flags = source.flags;
            for (const auto& [local, source_local] : remaps[i]) {
                const auto row = row_of.find(source_local);
                if (row == row_of.end()) continue;
                const std::size_t r = static_cast<std::size_t>(row->second);
                out.vertices.push_back(local);
                out.deltas.push_back({data.deltas[r * 3], data.deltas[r * 3 + 1], data.deltas[r * 3 + 2]});
                if ((source.flags & CO_MORPH_PART_NORMALS) != 0)
                    out.normals.push_back({data.normals[r * 3], data.normals[r * 3 + 1], data.normals[r * 3 + 2]});
                else
                    out.normals.push_back({0.0f, 0.0f, 0.0f});
            }
            if (!out.vertices.empty()) out_morph.parts.push_back(std::move(out));
        }
        out_morphs.push_back(std::move(out_morph));  // drivers keep an empty morph too
    }
    std::vector<const char*> names, part_ptrs;
    std::vector<float> params;
    std::vector<std::int32_t> morph_parts{0}, part_flags, part_rows{0}, vertices;
    std::vector<float> deltas, normals;
    for (const MorphOut& morph : out_morphs) {
        names.push_back(morph.name.c_str());
        params.insert(params.end(), morph.params.begin(), morph.params.end());
        for (const MorphOutPart& part : morph.parts) {
            part_ptrs.push_back(part.id.c_str());
            part_flags.push_back(part.flags);
            for (std::size_t r = 0; r < part.vertices.size(); ++r) {
                vertices.push_back(part.vertices[r]);
                deltas.insert(deltas.end(), part.deltas[r].begin(), part.deltas[r].end());
                normals.insert(normals.end(), part.normals[r].begin(), part.normals[r].end());
            }
            part_rows.push_back(static_cast<std::int32_t>(vertices.size()));
        }
        morph_parts.push_back(static_cast<std::int32_t>(part_ptrs.size()));
    }
    static constexpr float no_normals[3] = {};
    const float* normal_ptr = normals.empty() ? no_normals : normals.data();
    co_ok(co_doc_morphs_set(doc, static_cast<std::int32_t>(names.size()), names.data(), params.data(), morph_parts.data(), part_ptrs.data(),
                            part_flags.data(), part_rows.data(), vertices.data(), deltas.data(), normal_ptr));
}

void prune_images(co_doc* doc, const std::unordered_set<std::string>& keep) {
    const std::int32_t count = co_doc_entry_count(doc, CO_ENTRIES_IMAGES);
    if (count < 0) co_fail();
    std::vector<std::string> remove;
    for (std::int32_t i = 0; i < count; ++i) {
        const char* name = nullptr;
        co_ok(co_doc_entry_get(doc, CO_ENTRIES_IMAGES, i, &name, nullptr, nullptr));
        if (!name) throw std::runtime_error("an image entry has no name");
        if (!keep.contains(name)) remove.emplace_back(name);
    }
    for (const std::string& name : remove) co_ok(co_doc_entry_set(doc, CO_ENTRIES_IMAGES, name.c_str(), nullptr, 0));
}

struct MaterialOut {
    co_material raw{};
    std::string name, texture_file, layer;
    bool has_name = true, has_texture = false;
};

void write_face_textures(const MeshFile& file, co_doc* doc, const std::vector<co_material>& read_materials) {
    med_model* model = file.model.get();
    const std::int32_t mapping_count = med_mappings(model, nullptr, nullptr, 0);
    med_nonnegative(mapping_count);
    std::vector<co_face_mapping> all_mappings(static_cast<std::size_t>(mapping_count));
    const std::int32_t got = med_mappings(model, all_mappings.data(), nullptr, mapping_count);
    med_nonnegative(got);
    all_mappings.resize(static_cast<std::size_t>(std::min(got, mapping_count)));
    std::vector<co_face_mapping> mappings;
    for (const co_face_mapping& mapping : all_mappings) {
        const bool implicit_default = mapping.material_id == 0 && java_float_equal(mapping.u0, 0.0f) &&
                                      java_float_equal(mapping.v0, 0.0f) && java_float_equal(mapping.u1, 1.0f) &&
                                      java_float_equal(mapping.v1, 1.0f);
        if (!implicit_default) mappings.push_back(mapping);
    }
    if (mappings.empty()) {
        const std::int32_t flags = co_doc_flags(doc);
        if (flags < 0) co_fail();
        co_ok(co_doc_set_flags(doc, flags & ~CO_DOC_HAS_FACE_TEXTURES));
        prune_images(doc, {});
        return;
    }
    std::vector<MaterialOut> materials;
    const std::int32_t material_count = med_material_count(model);
    for (std::int32_t i = 0; i < material_count; ++i) {
        med_material m{};
        med_ok(med_material_at(model, i, &m));
        if (m.id == 0) continue;
        MaterialOut out;
        out.raw.material_id = m.id;
        out.raw.emissive = m.emissive;
        out.raw.tint_color = std::bit_cast<std::int32_t>(m.tint);
        out.raw.has_base_color = m.has_base;
        if (m.has_base) std::copy_n(m.base, 4, out.raw.base_color);
        out.has_name = m.name != nullptr;
        out.name = text(m.name);
        out.layer = m.layer == 1 ? "CUTOUT" : m.layer == 2 ? "TRANSLUCENT" : "OPAQUE";
        const auto picture = file.pictures.find(m.id);
        if (picture != file.pictures.end() && picture->second) {
            out.texture_file = "material_" + std::to_string(m.id) + ".png";
            out.has_texture = true;
        } else {
            const co_material* original = nullptr;
            for (const co_material& candidate : read_materials)
                if (candidate.material_id == m.id) original = &candidate;
            if (original && original->texture_file) {
                out.texture_file = text(original->texture_file);
                out.has_texture = true;
            }
        }
        materials.push_back(std::move(out));
    }
    for (MaterialOut& material : materials) {
        material.raw.name = material.has_name ? material.name.c_str() : nullptr;
        material.raw.texture_file = material.has_texture ? material.texture_file.c_str() : nullptr;
        material.raw.render_layer = material.layer.c_str();
    }
    std::vector<co_material> raw;
    raw.reserve(materials.size());
    for (const MaterialOut& material : materials) raw.push_back(material.raw);
    co_ok(co_doc_face_mappings_set(doc, mappings.data(), static_cast<std::int32_t>(mappings.size())));
    co_ok(co_doc_materials_set(doc, raw.empty() ? nullptr : raw.data(), static_cast<std::int32_t>(raw.size())));
    const std::int32_t flags = co_doc_flags(doc);
    if (flags < 0) co_fail();
    co_ok(co_doc_set_flags(doc, flags | CO_DOC_HAS_FACE_TEXTURES));
    std::unordered_set<std::string> pictures;
    for (const MaterialOut& material : materials) {
        if (material.has_texture && !material.texture_file.empty()) pictures.insert(material.texture_file);
    }
    prune_images(doc, pictures);
    for (const MaterialOut& material : materials) {
        const auto picture = file.pictures.find(material.raw.material_id);
        if (picture == file.pictures.end() || !picture->second) continue;
        const std::string name = "material_" + std::to_string(material.raw.material_id) + ".png";
        const std::string& png = picture->second->png;
        co_ok(co_doc_entry_set(doc, CO_ENTRIES_IMAGES, name.c_str(), reinterpret_cast<const std::uint8_t*>(png.data()),
                               static_cast<std::int64_t>(png.size())));
    }
}

template <typename T>
void put_mesh_array(co_doc* doc, std::int32_t which, const ArrayView<T>& array) {
    if (!array.present) {
        co_ok(co_doc_mesh_set_array(doc, which, nullptr, -1));
        return;
    }
    if (!array.values.empty() && !array.values.data()) throw std::runtime_error("a derived mesh array is missing");
    co_ok(co_doc_mesh_set_array(doc, which, array.values.data(), static_cast<std::int64_t>(array.values.size())));
}

Doc make_output_doc(const MeshFile& file, const MeshView& mesh) {
    Doc doc(co_doc_clone(file.read.get()));
    if (!doc) co_fail();
    const char* version = co_doc_get_string(doc.get(), CO_FIELD_VERSION);
    if (!version) co_fail();
    std::int32_t order = 0;
    co_ok(co_version_compare(version, "1.10", &order));
    if (order < 0) co_ok(co_doc_set_string(doc.get(), CO_FIELD_VERSION, "1.10"));
    co_ok(co_doc_set_string(doc.get(), CO_FIELD_OBJECT_NAME, file.name.c_str()));
    co_ok(co_doc_model_transform_set(doc.get(), file.placed.data()));
    const std::uint8_t* old_texture = nullptr;
    const std::int64_t old_size = co_doc_texture(doc.get(), &old_texture);
    if (old_size < 0) co_fail();
    const std::string empty;
    const std::string& own = file.own_texture ? *file.own_texture : empty;
    if (old_size > 0 && !old_texture) throw std::runtime_error("the model's own texture is missing");
    if (old_size != static_cast<std::int64_t>(own.size()) ||
        (old_size > 0 && std::memcmp(old_texture, own.data(), own.size()) != 0)) {
        if (own.empty())
            co_ok(co_doc_set_texture(doc.get(), nullptr, 0));
        else
            co_ok(co_doc_set_texture(doc.get(), reinterpret_cast<const std::uint8_t*>(own.data()), static_cast<std::int64_t>(own.size())));
    }
    put_mesh_array(doc.get(), CO_MESH_VERTICES, mesh.positions);
    put_mesh_array(doc.get(), CO_MESH_TEX_COORDS, mesh.uvs);
    put_mesh_array(doc.get(), CO_MESH_INDICES, mesh.indices);
    put_mesh_array(doc.get(), CO_MESH_TRIANGLE_FACE_IDS, mesh.triangle_faces);
    const std::int32_t flags = co_doc_flags(doc.get());
    if (flags < 0) co_fail();
    co_ok(co_doc_set_flags(doc.get(), flags | CO_DOC_HAS_MESH));
    const char* uv_mode = co_doc_get_string(doc.get(), CO_FIELD_UV_MODE);
    if (!uv_mode || !*uv_mode) co_ok(co_doc_set_string(doc.get(), CO_FIELD_UV_MODE, "FLAT"));
    return doc;
}

void save_shading(med_model* model, co_doc* doc) {
    const std::uint32_t zero_word = 0;
    const std::int32_t zero_vertex = 0;
    const std::int16_t zero_oct[2] = {};
    co_ok(co_doc_shading_set_smooth(doc, &zero_word, 0));
    co_ok(co_doc_shading_set_sharp_edges(doc, &zero_word, 0));
    co_ok(co_doc_shading_set_custom_normals(doc, &zero_vertex, zero_oct, 0));
    co_ok(co_doc_shading_set_auto_smooth(doc, nullptr));
    med_ok(med_shading_save(model, doc));
}

void write_parts_and_vertex_data(const MeshFile& file, co_doc* doc, const std::vector<PartInfo>& current,
                                 const std::vector<PartInfo>& originals, const MeshView& mesh,
                                 const std::vector<co_part>& read_parts) {
    const SkinData skin = read_skin(file.read.get());
    const GroupDataSet groups = read_groups(file.read.get());
    const MorphDataSet morphs = read_morphs(file.read.get());
    bool always_write = false;
    if (current.size() == 1) {
        const std::string& id = current.front().id;
        always_write = (!read_parts.empty() && skin.has_weight_for(id)) || !groups.groups.empty() || !morphs.morphs.empty();
    }
    const bool any_hidden = std::ranges::any_of(originals, [](const PartInfo& p) { return !p.visible; });
    const bool write_entries = !current.empty() &&
                               (current.size() > 1 || any_hidden || has_nondefault_transform(current) || always_write);
    if (!write_entries) {
        co_ok(co_doc_parts_set(doc, nullptr, 0));
        clear_skin(doc);
        clear_groups(doc);
        clear_morphs(doc);
        return;
    }
    const std::vector<std::array<std::int32_t, 4>> spans = compute_spans(current, mesh);
    std::vector<WrittenPart> written;
    written.reserve(current.size());
    for (std::size_t i = 0; i < current.size(); ++i) {
        WrittenPart part;
        part.info = current[i];
        part.info.visible = originals[i].visible;
        part.info.locked = originals[i].locked;
        part.span = spans[i];
        part.index = static_cast<std::int32_t>(i);
        written.push_back(std::move(part));
    }
    std::vector<co_part> raw(written.size());
    for (std::size_t i = 0; i < written.size(); ++i) {
        const PartInfo& part = written[i].info;
        co_part& out = raw[i];
        out.id = part.id.c_str();
        out.name = part.has_name ? part.name.c_str() : nullptr;
        out.parent_id = part.has_parent ? part.parent.c_str() : nullptr;
        out.bone_id = part.has_bone ? part.bone.c_str() : nullptr;
        std::copy_n(part.transform.begin(), 3, out.origin);
        std::copy_n(part.transform.begin() + 3, 3, out.pos);
        std::copy_n(part.transform.begin() + 6, 3, out.rot);
        std::copy_n(part.transform.begin() + 9, 3, out.scale);
        out.vertex_start = written[i].span[0];
        out.vertex_count = written[i].span[1];
        out.index_start = written[i].span[2];
        out.index_count = written[i].span[3];
        out.face_start = part.has_range ? part.face_start : 0;
        out.face_count = part.has_range ? part.face_count : 0;
        out.visible = part.visible ? 1 : 0;
        out.locked = part.locked ? 1 : 0;
    }
    co_ok(co_doc_parts_set(doc, raw.empty() ? nullptr : raw.data(), static_cast<std::int32_t>(raw.size())));
    if (read_parts.empty()) {
        // A partless input has no saved part identity to carry rows to; empty groups and morphs still keep their slots.
        clear_skin(doc);
        const std::vector<RowPairs> no_rows(written.size());
        write_groups(doc, groups, written, no_rows);
        write_morphs(doc, morphs, written, no_rows);
        return;
    }
    const std::vector<RowPairs> remaps = make_remaps(file.model.get(), written, current, mesh);
    write_skin(doc, file, skin, written, remaps, current);
    write_groups(doc, groups, written, remaps);
    write_morphs(doc, morphs, written, remaps);
}

std::string write_visible(const MeshFile& file, const std::vector<PartInfo>& originals) {
    Mesh derived(med_derived(file.model.get()));
    const MeshView mesh = mesh_view(derived.get());
    Doc doc = make_output_doc(file, mesh);
    const std::vector<co_part> read_parts = records<co_part>(file.read.get(), co_doc_parts_get);
    const std::vector<co_material> read_materials = records<co_material>(file.read.get(), co_doc_materials_get);
    write_face_textures(file, doc.get(), read_materials);
    std::vector<PartInfo> current = part_infos(file.model.get());
    if (current.size() != originals.size()) throw std::runtime_error("the part list changed while writing");
    for (std::size_t i = 0; i < current.size(); ++i) {
        current[i].visible = originals[i].visible;
        current[i].locked = originals[i].locked;
    }
    write_parts_and_vertex_data(file, doc.get(), current, originals, mesh, read_parts);
    save_shading(file.model.get(), doc.get());
    Bytes bytes(co_doc_write(doc.get()));
    if (!bytes) co_fail();
    const std::uint8_t* data = co_bytes_data(bytes.get());
    const std::int64_t size = co_bytes_size(bytes.get());
    if (size < 0 || (size > 0 && !data)) throw std::runtime_error("the model archive is missing");
    if (size == 0) return {};
    return {reinterpret_cast<const char*>(data), static_cast<std::size_t>(size)};
}

}  // namespace

std::string write_mesh(const MeshFile& file) {
    if (!file.model || !file.read) throw std::runtime_error("the model file is not open");
    const std::vector<PartInfo> originals = part_infos(file.model.get());
    const bool hidden = std::ranges::any_of(originals, [](const PartInfo& p) { return !p.visible; });
    Snapshot snapshot;
    std::string result;
    try {
        if (hidden) {
            snapshot.reset(med_capture(file.model.get()));
            if (!snapshot) med_fail();
            for (std::size_t i = 0; i < originals.size(); ++i) {
                if (originals[i].visible) continue;
                med_change change{};
                const std::int32_t rc = med_part_show(file.model.get(), static_cast<std::int32_t>(i), 1, &change);
                if (rc != MED_OK && rc != MED_NONE) med_fail();
            }
            check_bones(file.bones);
        }
        result = write_visible(file, originals);
        check_bones(file.bones);
    } catch (...) {
        if (snapshot) {
            med_change change{};
            med_ok(med_restore(file.model.get(), snapshot.get(), nullptr, &change));
            check_bones(file.bones);
        }
        throw;
    }
    if (snapshot) {
        med_change change{};
        med_ok(med_restore(file.model.get(), snapshot.get(), nullptr, &change));
        check_bones(file.bones);
    }
    return result;
}

}  // namespace mason::editor
