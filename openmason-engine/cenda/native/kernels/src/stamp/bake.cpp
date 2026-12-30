// From a mesh to a stamp: which way every triangle faces, whether a neighbour can hide it, and its layer.

#include "stamp.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mason::stamp {

namespace {

constexpr float kCellHalf = 0.5F;
constexpr float kPlane = 1e-4F;  // vertices this close share a plane
constexpr float kProtrudes = 1e-3F;
constexpr float kWhole = 1.0F - 1e-3F;  // the area of a side that counts as filled
// Beyond this many triangles the ray count, quadratic in them, gives way to the winding.
constexpr size_t kMaxRayTriangles = 4096;

const float* corner(const Vertices& v, size_t triangle, size_t c) { return v[triangle * 3 + c].position; }

// The axis all three corners share a coordinate on, or -1.
int32_t plane_axis(const Vertices& v, size_t t) {
    for (int32_t axis = 0; axis < 3; axis++) {
        const float a = corner(v, t, 0)[axis];
        if (std::fabs(a - corner(v, t, 1)[axis]) <= kPlane && std::fabs(a - corner(v, t, 2)[axis]) <= kPlane) return axis;
    }
    return -1;
}

std::array<float, 3> winding_normal(const Vertices& v, size_t t) {
    const float *a = corner(v, t, 0), *b = corner(v, t, 1), *c = corner(v, t, 2);
    const float e1x = b[0] - a[0], e1y = b[1] - a[1], e1z = b[2] - a[2];
    const float e2x = c[0] - a[0], e2y = c[1] - a[1], e2z = c[2] - a[2];
    float nx = e1y * e2z - e1z * e2y;
    float ny = e1z * e2x - e1x * e2z;
    float nz = e1x * e2y - e1y * e2x;
    const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (length > 1e-8F) {
        nx /= length;
        ny /= length;
        nz /= length;
    }
    return {nx, ny, nz};
}

size_t root(std::vector<size_t>& parent, size_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

uint64_t grid(float v) {
    const double cell = std::floor(static_cast<double>(v * (1.0F / kPlane)) + 0.5);
    return static_cast<uint64_t>(static_cast<int64_t>(std::clamp(cell, -2147483648.0, 2147483647.0)));
}

// The shell of each triangle: those that share a corner are one surface. By position, because authored meshes give every
// face its own vertices.
std::vector<size_t> shells(const Vertices& v, size_t triangles) {
    std::vector<size_t> parent(triangles);
    for (size_t i = 0; i < triangles; i++) parent[i] = i;
    std::unordered_map<uint64_t, size_t> first;
    first.reserve(triangles * 3);
    for (size_t t = 0; t < triangles; t++) {
        for (size_t c = 0; c < 3; c++) {
            const float* p = corner(v, t, c);
            const uint64_t key = (grid(p[0]) * 73856093U) ^ (grid(p[1]) * 19349663U) ^ (grid(p[2]) * 83492791U);
            const auto [at, added] = first.try_emplace(key, t);
            if (added) continue;
            const size_t a = root(parent, at->second), b = root(parent, t);
            if (a != b) parent[a] = b;
        }
    }
    for (size_t i = 0; i < triangles; i++) parent[i] = root(parent, i);
    return parent;
}

// Strictly inside: a point on an edge is not.
bool contains(const float a[2], const float b[2], const float c[2], float px, float py) {
    const float denominator = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
    if (std::fabs(denominator) < 1e-12F) return false;
    const float l1 = ((b[1] - c[1]) * (px - c[0]) + (c[0] - b[0]) * (py - c[1])) / denominator;
    const float l2 = ((c[1] - a[1]) * (px - c[0]) + (a[0] - c[0]) * (py - c[1])) / denominator;
    const float l3 = 1.0F - l1 - l2;
    return l1 > 0.0F && l2 > 0.0F && l3 > 0.0F;
}

struct Planes {
    std::vector<int32_t> axis;
    std::vector<float> at;
    std::vector<size_t> shell;  // empty: too many triangles to count rays through
};

// How many triangles of its own shell a ray along the axis crosses above triangle `t`. The ray starts at an uneven blend
// of the corners: the middle of a face lies on the diagonal the opposite face is split along, and would count as outside
// both of its halves.
int32_t crossings_above(const Vertices& v, const Planes& planes, size_t t) {
    const int32_t axis = planes.axis[t];
    const int32_t u = axis == 0 ? 1 : 0, w = axis == 2 ? 1 : 2;
    const float *a = corner(v, t, 0), *b = corner(v, t, 1), *c = corner(v, t, 2);
    const float pu = a[u] * 0.5F + b[u] * 0.3F + c[u] * 0.2F;
    const float pw = a[w] * 0.5F + b[w] * 0.3F + c[w] * 0.2F;
    int32_t crossings = 0;
    for (size_t o = 0; o < planes.axis.size(); o++) {
        if (planes.shell[o] != planes.shell[t] || planes.axis[o] != axis || planes.at[o] <= planes.at[t] + kPlane) continue;
        const float *oa = corner(v, o, 0), *ob = corner(v, o, 1), *oc = corner(v, o, 2);
        const float pa[2] = {oa[u], oa[w]}, pb[2] = {ob[u], ob[w]}, pc[2] = {oc[u], oc[w]};
        if (contains(pa, pb, pc, pu, pw)) crossings++;
    }
    return crossings;
}

// The side a triangle pokes out through, or -1 when it stays inside or pokes out through more than one: either
// neighbour's cell would show it.
int32_t protrusion(const Vertices& v, size_t t) {
    int32_t side = -1;
    for (size_t c = 0; c < 3; c++) {
        for (int32_t axis = 0; axis < 3; axis++) {
            const float at = corner(v, t, c)[axis];
            const bool above = at > kCellHalf + kProtrudes;
            if (!above && !(at < -kCellHalf - kProtrudes)) continue;
            const int32_t out = side_of(axis, above);
            if (side >= 0 && side != out) return -1;
            side = out;
        }
    }
    return side;
}

// Of a triangle seen along `axis`.
float area(const Vertices& v, size_t t, int32_t axis) {
    const int32_t u = axis == 0 ? 1 : 0, w = axis == 2 ? 1 : 2;
    const float *a = corner(v, t, 0), *b = corner(v, t, 1), *c = corner(v, t, 2);
    const float ux = b[u] - a[u], uy = b[w] - a[w], wx = c[u] - a[u], wy = c[w] - a[w];
    return std::fabs(ux * wy - uy * wx) * 0.5F;
}

}  // namespace

Faces classify(const mbs_mesh& mesh, float raise) {
    Faces out;
    const auto triangles = static_cast<size_t>(mesh.index_count / 3);
    Vertices& v = out.vertices;
    v.resize(triangles * 3);
    for (size_t i = 0; i < v.size(); i++) {
        const auto from = static_cast<size_t>(mesh.indices[i]);
        for (size_t k = 0; k < 3; k++) v[i].position[k] = mesh.positions[from * 3 + k];
        if (raise != 0.0F) v[i].position[1] += raise;
        for (size_t k = 0; k < 2; k++) v[i].uv[k] = mesh.uvs == nullptr ? 0.0F : mesh.uvs[from * 2 + k];
    }
    Planes planes;
    planes.axis.resize(triangles);
    planes.at.resize(triangles);
    for (size_t t = 0; t < triangles; t++) {
        planes.axis[t] = plane_axis(v, t);
        if (planes.axis[t] >= 0) planes.at[t] = corner(v, t, 0)[planes.axis[t]];
    }
    if (triangles <= kMaxRayTriangles) planes.shell = shells(v, triangles);

    out.side.resize(triangles);
    out.flush.resize(triangles);
    for (size_t t = 0; t < triangles; t++) {
        const int32_t axis = planes.axis[t];
        std::array<float, 3> n{};
        if (axis >= 0) {
            const float at = planes.at[t];
            const bool flush = std::fabs(std::fabs(at) - kCellHalf) <= kPlane;
            bool positive;
            if (flush) {
                positive = at > 0.0F;
            } else if (!planes.shell.empty()) {
                positive = (crossings_above(v, planes, t) & 1) == 0;  // an odd number: the solid lies above
            } else {
                positive = winding_normal(v, t)[static_cast<size_t>(axis)] >= 0.0F;
            }
            n[static_cast<size_t>(axis)] = positive ? 1.0F : -1.0F;
            out.side[t] = static_cast<int8_t>(side_of(axis, positive));
            out.flush[t] = flush;
        } else {
            n = winding_normal(v, t);
            const float *a = corner(v, t, 0), *b = corner(v, t, 1), *c = corner(v, t, 2);
            const float cx = (a[0] + b[0] + c[0]) * (1.0F / 3.0F);
            const float cy = (a[1] + b[1] + c[1]) * (1.0F / 3.0F);
            const float cz = (a[2] + b[2] + c[2]) * (1.0F / 3.0F);
            if (n[0] * cx + n[1] * cy + n[2] * cz < 0.0F) n = {-n[0], -n[1], -n[2]};
            const float ax = std::fabs(n[0]), ay = std::fabs(n[1]), az = std::fabs(n[2]);
            const int32_t most = ax >= ay && ax >= az ? 0 : ay >= az ? 1 : 2;
            out.side[t] = static_cast<int8_t>(side_of(most, n[static_cast<size_t>(most)] >= 0.0F));
        }
        for (size_t c = 0; c < 3; c++) std::copy(n.begin(), n.end(), v[t * 3 + c].normal);
    }
    return out;
}

bool upright(const mbs_mesh& mesh) {
    constexpr float kSame = 1e-3F;
    std::vector<std::array<float, 4>> planes;  // unit normal and offset
    for (int32_t t = 0; t < mesh.index_count / 3; t++) {
        const float* p[3];
        for (int32_t c = 0; c < 3; c++) p[c] = mesh.positions + static_cast<ptrdiff_t>(mesh.indices[t * 3 + c]) * 3;
        const float e1x = p[1][0] - p[0][0], e1y = p[1][1] - p[0][1], e1z = p[1][2] - p[0][2];
        const float e2x = p[2][0] - p[0][0], e2y = p[2][1] - p[0][1], e2z = p[2][2] - p[0][2];
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;
        const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (length < 1e-6F) continue;  // a sliver
        nx /= length;
        ny /= length;
        nz /= length;
        // A front and a back face are one plane: the first component that is not zero is positive.
        const bool flip = std::fabs(nx) > kSame ? nx < 0 : std::fabs(ny) > kSame ? ny < 0 : nz < 0;
        if (flip) {
            nx = -nx;
            ny = -ny;
            nz = -nz;
        }
        if (std::fabs(ny) > kSame) return false;
        const std::array<float, 4> plane = {nx, ny, nz, nx * p[0][0] + ny * p[0][1] + nz * p[0][2]};
        const bool known = std::any_of(planes.begin(), planes.end(), [&](const std::array<float, 4>& q) {
            return std::fabs(q[0] - plane[0]) < kSame && std::fabs(q[1] - plane[1]) < kSame
                   && std::fabs(q[2] - plane[2]) < kSame && std::fabs(q[3] - plane[3]) < kSame;
        });
        if (known) continue;
        planes.push_back(plane);
        if (planes.size() > 2) return false;
    }
    return !planes.empty();
}

int32_t side_layer(const mbs_layers& layers, int32_t side) {
    if (layers.tiles != nullptr) return mta_layer_of(layers.tiles, layers.block, layers.state, side);
    return layers.sides[side];
}

int32_t authored_layer(const mbs_layers& layers, int32_t id, int32_t side) {
    if (id < 0) return side_layer(layers, side);
    if (layers.tiles != nullptr) return mta_layer_of_authored(layers.tiles, layers.block, layers.state, id, side);
    for (int32_t i = layers.authored_count - 1; i >= 0; i--) {
        if (layers.authored[i] == id) return layers.authored_layers[i];
    }
    return side_layer(layers, side);
}

Stamp bake(const mbs_mesh& mesh, const mbs_layers& layers) {
    float raise = 0.0F;
    if (upright(mesh)) {
        float lowest = std::numeric_limits<float>::infinity();
        for (int32_t i = 0; i < mesh.vertex_count; i++) lowest = std::min(lowest, mesh.positions[i * 3 + 1]);
        raise = -kCellHalf - lowest;
        if (std::fabs(raise) < 1e-4F) raise = 0.0F;
    }
    const Faces faces = classify(mesh, raise);

    std::array<float, kSides> side_layers{};
    for (int32_t s = 0; s < kSides; s++) side_layers[static_cast<size_t>(s)] = static_cast<float>(side_layer(layers, s));
    std::array<float, kSides> covered{};
    Buckets buckets;
    for (size_t t = 0; t < faces.triangles(); t++) {
        const int32_t side = faces.side[t];
        int32_t place = kFlush;
        float layer = side_layers[static_cast<size_t>(side)];
        if (faces.flush[t]) {
            covered[static_cast<size_t>(side)] += area(faces.vertices, t, axis_of(side));
        } else {
            const int32_t out = protrusion(faces.vertices, t);
            place = out < 0 ? kInterior : kProtruding + out;
            if (mesh.triangle_faces != nullptr) {
                layer = static_cast<float>(authored_layer(layers, mesh.triangle_faces[t], side));
            }
        }
        Vertices& into = buckets[static_cast<size_t>(bucket(place, side))];
        for (size_t c = 0; c < 3; c++) {
            into.push_back(faces.vertices[t * 3 + c]);
            into.back().layer = layer;
        }
    }
    uint32_t occludes = 0;
    for (size_t s = 0; s < covered.size(); s++) {
        if (covered[s] >= kWhole) occludes |= 1U << s;
    }
    return pack(buckets, occludes);
}

}  // namespace mason::stamp
