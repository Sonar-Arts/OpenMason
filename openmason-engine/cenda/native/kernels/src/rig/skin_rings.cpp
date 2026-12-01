// Skinned normal rings (OpenMason #180): per vertex its welded one-ring, so a vertex shader can light skinned corners
// with the normal of the skinned SURFACE instead of the rest normal turned by one blended matrix. rig.h documents
// the layout (cr_skin_normal_rings).
#include "rig_internal.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace cenda::rig {
namespace {

constexpr int64_t kInt32Max = std::numeric_limits<int32_t>::max();

// One welded surface point: bit-equal positions are one point (seams of UVs / split normals join).
struct PosKey {
    uint32_t x, y, z;
    bool operator==(const PosKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct PosHash {
    size_t operator()(const PosKey& k) const {
        uint64_t h = 1469598103934665603ULL;
        for (uint32_t v : {k.x, k.y, k.z}) {
            h ^= v;
            h *= 1099511628211ULL;
        }
        return static_cast<size_t>(h);
    }
};

uint32_t bits(float f) {
    if (f == 0.0f) f = 0.0f;  // -0 welds with +0
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

struct Rings {
    std::vector<uint32_t> ranges;  // vertex_count x 2
    std::vector<uint32_t> data;
};

// Builds every ring (throws std::out_of_range on a bad index / range).
Rings build(const float* positions, int32_t vertex_count, const uint32_t* indices, int32_t index_count,
            const uint32_t* skin_ranges, const uint16_t* skin_influences, int32_t influence_count) {
    const size_t n = static_cast<size_t>(vertex_count);
    Rings out;
    out.ranges.assign(n * 2, 0u);

    // Weld ids and the first vertex seen at each welded point.
    std::vector<uint32_t> weld(n);
    std::vector<uint32_t> first;
    {
        std::unordered_map<PosKey, uint32_t, PosHash> ids;
        ids.reserve(n);
        for (size_t v = 0; v < n; ++v) {
            const PosKey k{bits(positions[v * 3]), bits(positions[v * 3 + 1]), bits(positions[v * 3 + 2])};
            auto [it, fresh] = ids.emplace(k, static_cast<uint32_t>(first.size()));
            if (fresh) first.push_back(static_cast<uint32_t>(v));
            weld[v] = it->second;
        }
    }
    const size_t welds = first.size();

    // Incident triangles per welded point (CSR).
    const size_t tris = static_cast<size_t>(index_count) / 3;
    for (size_t i = 0; i < tris * 3; ++i) {
        if (indices[i] >= static_cast<uint32_t>(vertex_count)) throw std::out_of_range("index outside the vertices");
    }
    std::vector<uint32_t> start(welds + 1, 0u);
    for (size_t t = 0; t < tris; ++t) {
        for (size_t c = 0; c < 3; ++c) ++start[weld[indices[t * 3 + c]] + 1];
    }
    for (size_t w = 0; w < welds; ++w) start[w + 1] += start[w];
    std::vector<uint32_t> incident(start[welds]);
    {
        std::vector<uint32_t> fill(start.begin(), start.end() - 1);
        for (size_t t = 0; t < tris; ++t) {
            for (size_t c = 0; c < 3; ++c) incident[fill[weld[indices[t * 3 + c]]]++] = static_cast<uint32_t>(t);
        }
    }

    // A vertex's influences as the GPU sees them (cr_skin_pack order); empty without a skin.
    auto skin_of = [&](uint32_t v, const uint16_t*& p, uint32_t& count) {
        p = nullptr;
        count = 0;
        if (skin_ranges == nullptr || skin_influences == nullptr) return;
        const uint32_t off = skin_ranges[v * 2], cnt = skin_ranges[v * 2 + 1];
        if (static_cast<uint64_t>(off) + cnt > static_cast<uint64_t>(influence_count)) {
            throw std::out_of_range("skin range outside the influences");
        }
        p = skin_influences + static_cast<size_t>(off) * 2;
        count = cnt;
    };
    auto same_skin = [&](uint32_t a, uint32_t b) {
        const uint16_t* pa;
        const uint16_t* pb;
        uint32_t ca, cb;
        skin_of(a, pa, ca);
        skin_of(b, pb, cb);
        if (ca != cb) return false;
        return ca == 0 || std::memcmp(pa, pb, static_cast<size_t>(ca) * 2 * sizeof(uint16_t)) == 0;
    };

    std::vector<uint32_t> local_weld;  // welded ids of this ring's neighbours (local index = position)
    std::vector<uint32_t> pairs;
    for (size_t v = 0; v < n; ++v) {
        const uint32_t w = weld[v];
        local_weld.clear();
        pairs.clear();
        bool uniform = true;
        auto local = [&](uint32_t vertex) -> uint32_t {
            const uint32_t id = weld[vertex];
            for (size_t i = 0; i < local_weld.size(); ++i) {
                if (local_weld[i] == id) return static_cast<uint32_t>(i);
            }
            local_weld.push_back(id);
            if (uniform && !same_skin(static_cast<uint32_t>(v), vertex)) uniform = false;
            return static_cast<uint32_t>(local_weld.size() - 1);
        };
        for (uint32_t s = start[w]; s < start[w + 1]; ++s) {
            const uint32_t t = incident[s];
            const uint32_t c[3] = {indices[t * 3], indices[t * 3 + 1], indices[t * 3 + 2]};
            int k = -1, at_self = 0;
            for (int i = 0; i < 3; ++i) {
                if (weld[c[i]] == w) {
                    k = i;
                    ++at_self;
                }
            }
            if (at_self != 1) continue;  // degenerate at this point
            const uint32_t a = local(c[(k + 1) % 3]), b = local(c[(k + 2) % 3]);
            if (a < CR_RING_MAX_NEIGHBORS && b < CR_RING_MAX_NEIGHBORS && pairs.size() < CR_RING_MAX_TRIANGLES) {
                pairs.push_back(a | (b << 16));
            }
        }
        if (uniform || pairs.empty()) continue;  // empty ring: the blended matrix is exact here
        const size_t neighbours = std::min<size_t>(local_weld.size(), CR_RING_MAX_NEIGHBORS);
        const size_t off = out.data.size();
        if (static_cast<int64_t>(off + neighbours + pairs.size()) > kInt32Max) {
            throw std::length_error("more than INT32_MAX ring records");
        }
        for (size_t i = 0; i < neighbours; ++i) out.data.push_back(first[local_weld[i]]);
        out.data.insert(out.data.end(), pairs.begin(), pairs.end());
        out.ranges[v * 2] = static_cast<uint32_t>(off);
        out.ranges[v * 2 + 1] = static_cast<uint32_t>(neighbours) | (static_cast<uint32_t>(pairs.size()) << 8);
    }
    return out;
}

template <class F>
int32_t run(const char* fn, F&& body) {
    try {
        return body();
    } catch (const std::out_of_range& e) {
        set_error(std::string(fn) + ": " + e.what());
        return CR_ERR_RANGE;
    } catch (const std::bad_alloc&) {
        set_error(std::string(fn) + ": out of memory");
        return CR_ERR_ARG;
    } catch (const std::exception& e) {
        set_error(std::string(fn) + ": " + e.what());
        return CR_ERR_RANGE;
    }
}

bool bad_args(const float* positions, int32_t vertex_count, const uint32_t* indices, int32_t index_count,
              int32_t influence_count) {
    return positions == nullptr || vertex_count < 0 || index_count < 0 || influence_count < 0
           || (index_count > 0 && indices == nullptr);
}

}  // namespace
}  // namespace cenda::rig

using namespace cenda::rig;

extern "C" {

int32_t cr_skin_normal_rings_size(const float* positions, int32_t vertex_count, const uint32_t* indices,
                                  int32_t index_count, const uint32_t* skin_ranges, const uint16_t* skin_influences,
                                  int32_t influence_count) {
    if (bad_args(positions, vertex_count, indices, index_count, influence_count)) {
        set_error("cr_skin_normal_rings_size: bad arguments");
        return CR_ERR_ARG;
    }
    return run("cr_skin_normal_rings_size", [&]() -> int32_t {
        return static_cast<int32_t>(
                build(positions, vertex_count, indices, index_count, skin_ranges, skin_influences, influence_count)
                        .data.size());
    });
}

int32_t cr_skin_normal_rings(const float* positions, int32_t vertex_count, const uint32_t* indices,
                             int32_t index_count, const uint32_t* skin_ranges, const uint16_t* skin_influences,
                             int32_t influence_count, int32_t data_capacity, uint32_t* out_ranges,
                             uint32_t* out_data) {
    if (bad_args(positions, vertex_count, indices, index_count, influence_count) || out_ranges == nullptr
        || data_capacity < 0 || (data_capacity > 0 && out_data == nullptr)) {
        set_error("cr_skin_normal_rings: bad arguments");
        return CR_ERR_ARG;
    }
    return run("cr_skin_normal_rings", [&]() -> int32_t {
        Rings r = build(positions, vertex_count, indices, index_count, skin_ranges, skin_influences, influence_count);
        if (static_cast<int64_t>(r.data.size()) > data_capacity) {
            set_error("cr_skin_normal_rings: data_capacity < cr_skin_normal_rings_size");
            return CR_ERR_ARG;
        }
        std::copy(r.ranges.begin(), r.ranges.end(), out_ranges);
        std::copy(r.data.begin(), r.data.end(), out_data);
        return CR_OK;
    });
}

}  // extern "C"
