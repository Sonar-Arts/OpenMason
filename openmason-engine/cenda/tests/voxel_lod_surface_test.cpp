// ctest voxel_lod_surface: unexplored land in the octree LOD (voxel_world.h "UNEXPLORED LAND").
//  - replay: the heightfield mesh of recorded footprints against what Stonebreak's FastLodMesher made of the same samples
//    (fixtures/lod_surface/fastlod.bin; the Java is gone). Both are taken apart into unit faces, so that merging differently
//    does not matter; every top with its height, layer and four normals, every wall, border wall, notch and water sheet has
//    to be there bit for bit. Two things differ on purpose, see check_walls;
//  - boxes, footprints of high levels, cells made of a grid;
//  - the runtime over fake generators: cover without FALLBACK, explored land taking over, nothing estimated persisted, the
//    limit of calls at a time with edits going on beside blocked calls, order by distance, retries, closing, a changed
//    quality, kept grids, remembered columns, cubes saved late.
// CV_LOD_ONLY=<substring> runs only matching tests.
#include "cenda/kernels.h"
#include "cenda/voxel_world.h"
#include "cv_internal.hpp"
#include "lod_internal.hpp"

#if defined(_WIN32)
#include <process.h>
#define CV_TEST_PID() _getpid()
#else
#include <unistd.h>
#define CV_TEST_PID() ::getpid()
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

using namespace cenda::voxel;
using namespace cenda::voxel::lod;

namespace {

std::atomic<int> g_failures{0};
std::atomic<int> g_checks{0};

#define CHECK(...)                                                                                  \
    do {                                                                                            \
        ++g_checks;                                                                                 \
        if (!(__VA_ARGS__)) {                                                                       \
            ++g_failures;                                                                           \
            if (g_failures < 40) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
        }                                                                                           \
    } while (0)

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- replay ---------------------------------------------------------------------------------------------------------
constexpr int64_t kWorldFloor = -384;   // of the recorded world; its half-block y counted from there
constexpr uint16_t kStone = 3;          // its block id

struct Reader {
    std::vector<uint8_t> b;
    size_t at = 0;
    uint64_t take(int n) {
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<uint64_t>(b.at(at++)) << (8 * i);
        return v;
    }
    int32_t i32() { return static_cast<int32_t>(take(4)); }
    uint32_t u32() { return static_cast<uint32_t>(take(4)); }
    int64_t i64() { return static_cast<int64_t>(take(8)); }
};

// u64 raw size, then a zstd frame.
Reader open_fixture(const char* name) {
    std::ifstream in(std::string(LOD_SURFACE_FIXTURES) + "/" + name, std::ios::binary);
    const std::vector<uint8_t> z((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Reader r;
    CHECK(z.size() > 8);
    if (z.size() <= 8) return r;
    uint64_t size = 0;
    std::memcpy(&size, z.data(), 8);
    r.b.resize(static_cast<size_t>(size));
    CHECK(ck_zstd_decompress(r.b.data(), static_cast<int64_t>(size), z.data() + 8, static_cast<int64_t>(z.size()) - 8) ==
          static_cast<int64_t>(size));
    return r;
}

struct RecordedFaces final : FaceLookup {
    void face(uint16_t id, int face, uint32_t* layer, bool* alpha) const override {
        *layer = (id * 6u + static_cast<uint32_t>(face)) & 4095u;
        *alpha = false;
    }
};

// One block of one face: face, position on it, layer and light.
using Unit = std::tuple<int, int64_t, int64_t, int64_t, uint32_t, bool>;
// One cell's smooth top: x, z, y, layer, normals.
using Top = std::tuple<int64_t, int64_t, int64_t, uint32_t, uint32_t, uint32_t>;
struct Faces {
    std::vector<Unit> units;
    std::vector<Top> tops;
    std::vector<std::tuple<int64_t, int64_t, int64_t>> water;   // x, z, y of each block of a sheet
    void done() {
        std::sort(units.begin(), units.end());
        std::sort(tops.begin(), tops.end());
        std::sort(water.begin(), water.end());
    }
};

// A rectangle in blocks from its min corner; w along x (faces 0..3) or z, h along z (0, 1) or y.
void take_apart(Faces& to, int cell, int face, int64_t x, int64_t y, int64_t z, int64_t w, int64_t h, uint32_t layer, bool lit, bool smooth,
                uint32_t n01, uint32_t n23) {
    if (smooth) {
        for (int64_t a = 0; a < w; a += cell) {
            for (int64_t b = 0; b < h; b += cell) to.tops.emplace_back(x + a, z + b, y, layer, n01, n23);
        }
        return;
    }
    for (int64_t a = 0; a < w; ++a) {
        for (int64_t b = 0; b < h; ++b) {
            if (face <= 1) to.units.emplace_back(face, x + a, y, z + b, layer, lit);
            else if (face <= 3) to.units.emplace_back(face, x + a, y + b, z, layer, lit);
            else to.units.emplace_back(face, x, y + b, z + a, layer, lit);
        }
    }
}

struct Quad {
    uint32_t w[4];
    int face() const { return static_cast<int>(w[0] >> 29); }
    bool fine() const { return ((w[1] >> 30) & 1u) != 0; }
    bool all_fine() const { return fine() && w[2] == 0xFFFFFFFFu; }
    int64_t y() const { return static_cast<int64_t>((w[0] >> 18) & 2047u) - 1024; }
    int64_t x() const { return all_fine() ? static_cast<int64_t>(w[3] & 0xFFFFu) - 64 : static_cast<int64_t>(w[0] & 511u) - 8; }
    int64_t z() const { return all_fine() ? static_cast<int64_t>(w[3] >> 16) - 64 : static_cast<int64_t>((w[0] >> 9) & 511u) - 8; }
    int64_t width() const { return static_cast<int64_t>(w[1] & 63u); }
    int64_t height() const { return static_cast<int64_t>((w[1] >> 6) & 2047u); }
    uint32_t layer() const { return (w[1] >> 17) & 4095u; }
    bool alpha() const { return ((w[1] >> 29) & 1u) != 0; }
    bool lit() const { return (w[1] >> 31) != 0; }
};

std::vector<Quad> quads_of(const std::vector<uint8_t>& b) {
    std::vector<Quad> q(b.size() / 16);
    if (!q.empty()) std::memcpy(q.data(), b.data(), b.size());
    return q;
}

// Fine quads of a mesh, as blocks (levels up to 5).
void take_mesh_apart(Faces& to, const MeshBuild& m) {
    const int cell = 1 << m.key.level;
    const int64_t oy = node_origin(m.key.y, m.key.level);
    for (const Quad& q : quads_of(m.quads)) {
        CHECK(q.fine());
        const int64_t s = q.all_fine() ? 1 : cell;
        const bool smooth = q.face() == 0 && !q.all_fine();
        take_apart(to, cell, q.face(), q.x() * s, q.y() + oy, q.z() * s, q.width() * s, q.face() <= 1 ? q.height() * s : q.height(), q.layer(),
                   q.lit(), smooth, q.w[2], q.w[3]);
    }
    for (const Quad& q : quads_of(m.water)) {
        const int64_t s = q.all_fine() ? 1 : cell;
        CHECK(q.fine() && q.face() == 0);
        for (int64_t a = 0; a < q.width() * s; ++a) {
            for (int64_t b = 0; b < q.height() * s; ++b) to.water.emplace_back(q.x() * s + a, q.z() * s + b, q.y() + oy);
        }
    }
}

MeshBuild mesh_whole(const SurfaceGrid& g, int level, int64_t fx, int64_t fz, int64_t min_y, int64_t max_y, uint16_t fill, uint16_t fluid,
                     const FaceLookup& faces) {
    MeshBuild whole;
    int carriers = 0;
    const int64_t span = int64_t{kEdge} << level;
    for (int64_t ny = cenda::floor_div64(min_y, span); ny <= cenda::floor_div64(max_y, span); ++ny) {
        MeshBuild m;
        mesh_surface(g, NodeKey{level, fx, ny, fz}, min_y, fill, fluid, faces, m);
        if (m.empty()) continue;
        ++carriers;
        whole = std::move(m);
    }
    CHECK(carriers == 1);
    return whole;
}

// FastLOD drew nodes of 16 blocks. Where two of them met inside a footprint it put unlit walls and, above level 0, could not
// see whether the neighbour had been cut, so that the wall there had one layer instead of bands. Both are gone; everything else
// on those planes is compared without its layer, and the planes in between and on the footprint's edges with it.
void check_walls(const char* name, int level, const Faces& want, const Faces& have) {
    const int64_t across = int64_t{32} << level;
    const auto seam = [&](const Unit& u) {
        const auto [face, x, y, z, layer, lit] = u;
        if (face <= 1) return false;
        const int64_t plane = face <= 3 ? z : x;
        return plane % 16 == 0 && plane != 0 && plane != across;
    };
    std::vector<Unit> a, b, sa, sb;
    int64_t unlit = 0;
    for (const Unit& u : want.units) {
        if (!seam(u)) a.push_back(u);
        else if (std::get<5>(u)) sa.push_back(u);
        else ++unlit;
    }
    for (const Unit& u : have.units) {
        if (!seam(u)) b.push_back(u);
        else sb.push_back(u);
    }
    CHECK(a == b);
    CHECK(sa.size() == sb.size());
    int64_t layers = 0, moved = 0;
    for (size_t i = 0; i < sa.size() && i < sb.size(); ++i) {
        // Sorted by place first (at most one lit wall per block of a plane).
        const auto [fa, xa, ya, za, la, lita] = sa[i];
        const auto [fb, xb, yb, zb, lb, litb] = sb[i];
        moved += std::tie(fa, xa, ya, za, lita) != std::tie(fb, xb, yb, zb, litb) ? 1 : 0;
        layers += la != lb ? 1 : 0;
    }
    CHECK(moved == 0);
    if (level == 0) CHECK(layers == 0);
    std::printf("  %s: %zu tops, %zu blocks of walls and notches, %zu of water; on 16-block seams %lld unlit gone, %lld of %zu banded\n",
                name, want.tops.size(), a.size(), want.water.size(), static_cast<long long>(unlit), static_cast<long long>(layers), sa.size());
}

void test_replay() {
    Reader r = open_fixture("fastlod.bin");
    if (r.b.empty()) return;
    const RecordedFaces faces;
    const int count = r.i32();
    CHECK(count == 13);
    int64_t mouths = 0, wet = 0, moved = 0;
    for (int n = 0; n < count; ++n) {
        const int level = r.i32();
        const int64_t fx = r.i64(), fz = r.i64();
        SurfaceGrid g;
        g.columns.resize(kGridColumns);
        for (cv_lod_column& c : g.columns) {
            c.top = r.i32();
            c.water = r.i32();
            c.mouth_floor = r.i32();
            c.mouth_water = r.i32();
            c.top_id = static_cast<uint16_t>(r.take(2));
            c.under_id = static_cast<uint16_t>(r.take(2));
            c.mouth_share = static_cast<uint8_t>(r.take(1));
            c.flags = static_cast<uint8_t>(r.take(1));
            c.reserved = static_cast<uint16_t>(r.take(2));
            mouths += c.mouth_floor != CV_LOD_NONE ? 1 : 0;
            wet += c.mouth_water != CV_LOD_NONE ? 1 : 0;
        }
        measure_surface(g);
        const int cell = 1 << level;
        const int64_t across = int64_t{32} << level;
        Faces want;
        for (int64_t chunk = 0; chunk < (across / 16) * (across / 16); ++chunk) {
            const int64_t ox = r.i32() - fx * across, oz = r.i32() - fz * across;
            for (int i = r.i32(); i > 0; --i) {   // MmsLodQuadCodec: half blocks, y from the world's floor
                const uint32_t a = r.u32(), b = r.u32(), c = r.u32(), d = r.u32();
                take_apart(want, cell, static_cast<int>(a >> 29), static_cast<int64_t>(a & 511u) - 8 + ox,
                           static_cast<int64_t>((a >> 18) & 2047u) / 2 + kWorldFloor, static_cast<int64_t>((a >> 9) & 511u) - 8 + oz, (b & 63u) / 2,
                           ((b >> 6) & 2047u) / 2, (b >> 17) & 4095u, (b >> 31) != 0, ((b >> 30) & 1u) != 0, c, d);
            }
            const int64_t cx = chunk % (across / 16), cz = chunk / (across / 16);
            const auto sampled = [&](int64_t x, int64_t z) -> const cv_lod_column& {   // block of the footprint
                return g.columns[static_cast<size_t>((z / cell + 1) * (kEdge + 2) + x / cell + 1)];
            };
            std::set<int32_t> levels;
            for (int64_t x = cx * 16; x < cx * 16 + 16; x += cell) {
                for (int64_t z = cz * 16; z < cz * 16 + 16; z += cell) {
                    const cv_lod_column& c = sampled(x, z);
                    if (c.water > c.top) levels.insert(c.water);
                }
            }
            for (int i = r.i32(); i > 0; --i) {   // MmsWaterQuadCodec: the cell under whose top the sheet lies
                const uint32_t a = r.u32();
                r.u32();
                r.u32();
                const uint32_t d = r.u32();
                for (uint32_t x = 0; x <= (d & 15u); ++x) {
                    for (uint32_t z = 0; z <= ((d >> 4) & 15u); ++z) {
                        const int64_t bx = static_cast<int64_t>((a & 255u) + x) + ox, bz = static_cast<int64_t>(((a >> 18) & 255u) + z) + oz;
                        int64_t y = static_cast<int64_t>((a >> 8) & 1023u) + kWorldFloor;
                        // FastLOD drew all water of a node at the level of its last cell; here each cell has its own.
                        const cv_lod_column& c = sampled(bx, bz);
                        if (levels.size() > 1 && c.water > c.top) {
                            CHECK(levels.count(static_cast<int32_t>(y)) == 1);
                            moved += y != c.water ? 1 : 0;
                            y = c.water;
                        }
                        want.water.emplace_back(bx, bz, y);
                    }
                }
            }
        }
        want.done();
        Faces have;
        take_mesh_apart(have, mesh_whole(g, level, fx, fz, kWorldFloor, 640, kStone, 0, faces));
        have.done();
        CHECK(want.tops == have.tops);
        CHECK(want.water == have.water);
        check_walls(("footprint " + std::to_string(n) + " L" + std::to_string(level)).c_str(), level, want, have);
    }
    CHECK(r.at == r.b.size());
    CHECK(mouths > 500 && wet > 100 && moved > 0);
    std::printf("  %lld blocks of water at their own level instead of their node's\n", static_cast<long long>(moved));
}

// ---- grids made here ----------------------------------------------------------------------------------------------------
constexpr uint16_t AIR = 0, STONE = 1, GRASS = 2, WATER = 3, LOG = 4, LEAVES = 5, DIRT = 7;

SurfaceGrid flat_grid(int32_t top) {
    SurfaceGrid g;
    g.columns.assign(kGridColumns, cv_lod_column{top, CV_LOD_NONE, CV_LOD_NONE, CV_LOD_NONE, GRASS, DIRT, 0, 0, 0});
    return g;
}

struct IdFaces final : FaceLookup {
    void face(uint16_t id, int face, uint32_t* layer, bool* alpha) const override {
        *layer = id * 8u + static_cast<uint32_t>(face);
        *alpha = id == LEAVES;
    }
};

void test_shapes() {
    const IdFaces faces;
    // Flat ground is one quad and four border walls.
    SurfaceGrid g = flat_grid(100);
    measure_surface(g);
    MeshBuild m = mesh_whole(g, 2, 0, 0, -384, 640, STONE, WATER, faces);
    CHECK(m.quad_count == 5 && m.water_count == 0);
    CHECK(m.key.y == 0 && m.aabb_max[1] == 25.0f && m.aabb_min[1] == 16.0f);   // 100 / 4 down to floor16(100 - 32) / 4
    // A trunk without a top, a crown with top and underside, reaching over the edge.
    g.boxes = {{0, 0, 1, 1, 100, 104, LOG, 0}, {-2, -2, 3, 3, 103, 106, LEAVES, CV_LOD_BOX_TOP | CV_LOD_BOX_BOTTOM | CV_LOD_BOX_CUTOUT}};
    measure_surface(g);
    m = mesh_whole(g, 2, 0, 0, -384, 640, STONE, WATER, faces);
    CHECK(m.quad_count == 5 + 4 + 6);
    int cutout = 0;
    for (const Quad& q : quads_of(m.quads)) {
        if (q.alpha()) {
            ++cutout;
            CHECK(q.all_fine() && q.x() >= -2 && q.z() >= -2 && q.width() == 5 && q.layer() / 8 == LEAVES);
            CHECK(q.height() == (q.face() <= 1 ? 5 : 3));
        }
    }
    CHECK(cutout == 6);
    CHECK(m.aabb_min[0] == -0.5f && m.aabb_max[1] == 26.5f);
    // Its cells: ground FULL two cells down, the crown solid where it fills half a cell.
    NodeData d;
    node_from_surface(d, NodeKey{2, 0, 0, 0}, g, -384, 640, AIR, STONE, WATER);
    CHECK(d.complete && d.estimate && !d.uniform);
    CHECK(d.cell(cell_index(5, 24, 5)) == kSolid && d.id(cell_index(5, 24, 5)) == GRASS);
    CHECK(d.cell(cell_index(5, 22, 5)) == (kSolid | kFull) && d.id(cell_index(5, 10, 5)) == STONE);
    CHECK(d.cell(cell_index(5, 25, 5)) == kAir);
    CHECK(d.id(cell_index(0, 26, 0)) == LEAVES || d.cell(cell_index(0, 26, 0)) == kAir);
    // Every level a policy can ask for: heights and widths stay inside the record.
    for (int level = 0; level <= CV_LOD_MAX_LEVEL; ++level) {
        SurfaceGrid tall = flat_grid(-300);
        for (size_t i = 0; i < tall.columns.size(); i += 3) {
            tall.columns[i].top = 600;
            tall.columns[i].mouth_floor = 500;
            tall.columns[i].mouth_share = 200;
        }
        measure_surface(tall);
        const MeshBuild t = mesh_whole(tall, level, 3, -2, -384, 640, STONE, WATER, faces);
        const int64_t unit = level > 5 ? int64_t{1} << (level - 5) : 1;
        int64_t lo = INT64_MAX, hi = INT64_MIN;
        for (const Quad& q : quads_of(t.quads)) {
            CHECK(q.width() >= 1 && q.height() >= 1);
            if (q.face() >= 2) lo = std::min(lo, q.y() * unit + node_origin(t.key.y, level));
            if (q.face() == 0) hi = std::max(hi, q.y() * unit + node_origin(t.key.y, level));
        }
        CHECK(lo <= -300 && lo > -384 - unit && hi <= 600 && hi > 600 - 2 * unit);
    }
}

void test_grid_records() {
    SurfaceGrid g = flat_grid(12);
    for (size_t i = 0; i < g.columns.size(); ++i) {
        g.columns[i] = cv_lod_column{static_cast<int32_t>(i) - 300, static_cast<int32_t>(i), -5, CV_LOD_NONE, static_cast<uint16_t>(i), 9,
                                     static_cast<uint8_t>(i), 1, 0};
    }
    g.boxes = {{-3, 1, 5, 9, -20, 40, LOG, 7}};
    g.flags = 3;
    measure_surface(g);
    std::vector<uint8_t> b;
    encode_grid(g, FootKey{3, -7, 9}, b);
    SurfaceGrid back;
    CHECK(decode_grid(b.data(), b.size(), FootKey{3, -7, 9}, back) == CV_OK);
    CHECK(back.digest == g.digest && back.high == g.high && back.flags == 3 && back.boxes.size() == 1);
    CHECK(std::memcmp(back.columns.data(), g.columns.data(), g.columns.size() * sizeof(cv_lod_column)) == 0);
    CHECK(decode_grid(b.data(), b.size(), FootKey{3, -7, 8}, back) == CV_ERR_CORRUPT);
    for (const size_t cut : {size_t{0}, size_t{35}, b.size() - 1}) CHECK(decode_grid(b.data(), cut, FootKey{3, -7, 9}, back) == CV_ERR_CORRUPT);
}

// ---- runtime -------------------------------------------------------------------------------------------------------------
std::string tmp_dir(const char* name) {
    const auto base = std::filesystem::temp_directory_path() /
                      ("cv_lod_surface_" + std::to_string(static_cast<long long>(CV_TEST_PID())) + "_" + name);
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(base);
    return base.string();
}

int32_t ground(int64_t x, int64_t z) { return 40 + static_cast<int32_t>(((x >> 3) + (z >> 4)) % 9); }

// A generator whose answers can be held back or refused.
struct FakeLand {
    cv_generator table{};
    std::mutex m;
    std::condition_variable cv;
    bool hold = false;
    std::atomic<bool> fail{false};
    int inside = 0, most = 0;
    std::vector<std::tuple<int, int64_t, int64_t, uint32_t, int32_t>> calls;   // cell, x0, z0, flags, distance

    FakeLand() {
        table.abi = CV_ABI_VERSION;
        table.populate_reach = 1;
        table.user = this;
        table.lod_surface = surface;
    }
    static int32_t surface(void* user, int64_t x0, int64_t z0, int32_t cells, int32_t cell, uint32_t flags, int32_t distance, cv_lod_column* out,
                           cv_lod_box* boxes, int32_t cap) {
        auto& s = *static_cast<FakeLand*>(user);
        {
            std::unique_lock<std::mutex> lk(s.m);
            s.calls.emplace_back(cell, x0, z0, flags, distance);
            s.most = std::max(s.most, ++s.inside);
            s.cv.notify_all();
            s.cv.wait(lk, [&] { return !s.hold; });
            --s.inside;
        }
        if (s.fail) return -1;
        for (int z = -1; z <= cells; ++z) {
            for (int x = -1; x <= cells; ++x) {
                out[(z + 1) * (cells + 2) + x + 1] =
                    cv_lod_column{ground(x0 + int64_t{x} * cell, z0 + int64_t{z} * cell), CV_LOD_NONE, CV_LOD_NONE, CV_LOD_NONE, GRASS, DIRT,
                                  0, 0, 0};
            }
        }
        if ((flags & CV_LOD_SURFACE_TREES) == 0) return 0;
        const int32_t trees = 300;   // more than the first guess, so that it is asked twice
        for (int32_t i = 0; i < trees && i < cap; ++i) boxes[i] = cv_lod_box{i % 32, i / 32, i % 32 + 1, i / 32 + 1, 50, 55, LOG, CV_LOD_BOX_TOP};
        return trees;
    }
    void let_go() {
        std::lock_guard<std::mutex> g(m);
        hold = false;
        cv.notify_all();
    }
    bool wait_inside(int n) {
        std::unique_lock<std::mutex> lk(m);
        return cv.wait_for(lk, std::chrono::seconds(20), [&] { return inside >= n; });
    }
    size_t count() {
        std::lock_guard<std::mutex> g(m);
        return calls.size();
    }
};

cv_world* make_world() {
    static const uint16_t flags[8] = {
        0, CV_BLOCK_CUBE | CV_BLOCK_OPAQUE, CV_BLOCK_CUBE | CV_BLOCK_OPAQUE, CV_BLOCK_TRANSLUCENT, CV_BLOCK_CUBE | CV_BLOCK_OPAQUE, CV_BLOCK_CUBE, 0,
        CV_BLOCK_CUBE | CV_BLOCK_OPAQUE};
    cv_world_desc d{};
    d.min_y = -64;
    d.max_y = 192;
    cv_world* w = cv_world_create(&d);
    cv_block_table_set(w, flags, 8);
    return w;
}

// The real land: a block lower than the generator says, of stone.
void explore(cv_world* w, int64_t cx, int64_t cz) {
    std::vector<uint16_t> ids(CV_CUBE_CELLS);
    for (int64_t cy = 0; cy < 2; ++cy) {
        for (int y = 0; y < 32; ++y) {
            for (int z = 0; z < 32; ++z) {
                for (int x = 0; x < 32; ++x) {
                    ids[static_cast<size_t>(CV_CELL_INDEX(x, y, z))] = cy * 32 + y < ground(cx * 32 + x, cz * 32 + z) - 1 ? STONE : AIR;
                }
            }
        }
        CHECK(cv_cube_write_ids(w, cx, cy, cz, ids.data()) == CV_OK);
    }
}

cv_lod* make_lod(cv_world* w, const std::string& dir, cv_store* cubes = nullptr, uint64_t content = 1, int workers = 4) {
    cv_lod_desc d{};
    d.max_level = 4;
    d.worker_threads = workers;
    d.fill_id = STONE;
    d.content_version = content;
    d.store_dir = dir.empty() ? nullptr : dir.c_str();
    d.cube_store = cubes;
    d.flags = CV_LOD_RESET_ON_MISMATCH;
    return cv_lod_create(w, &d);
}

cv_lod_source source_of(const FakeLand& land, uint32_t flags = 0, uint64_t version = 1) {
    return cv_lod_source{&land.table, version, 2, 1, 0, flags};
}

void look(cv_lod* lod, int64_t x, int64_t z, int radius, int max_level = 3, int depth = 3) {
    const cv_lod_viewer v{x, 60, z};
    const cv_lod_policy p{48, max_level, radius, depth, -1, 0, {}};
    CHECK(cv_lod_set_view(lod, &v, 1, &p) == CV_OK);
}

using Foot = std::tuple<int, int64_t, int64_t>;
struct Seen {
    std::map<std::tuple<int, int64_t, int64_t, int64_t>, uint64_t> nodes;   // digest
    std::set<Foot> fallback;
    std::set<Foot> feet() const {
        std::set<Foot> f;
        for (const auto& [k, d] : nodes) f.insert({std::get<0>(k), std::get<1>(k), std::get<3>(k)});
        return f;
    }
    // Columns within the radius covered exactly once.
    bool covers(int64_t x, int64_t z, int radius) const {
        const std::set<Foot> f = feet();
        for (int64_t cx = (x - radius) >> 5; cx <= (x + radius) >> 5; ++cx) {
            for (int64_t cz = (z - radius) >> 5; cz <= (z + radius) >> 5; ++cz) {
                const double dx = std::max({static_cast<double>(cx * 32 - x), 0.0, static_cast<double>(x - cx * 32 - 32)});
                const double dz = std::max({static_cast<double>(cz * 32 - z), 0.0, static_cast<double>(z - cz * 32 - 32)});
                if (dx * dx + dz * dz > static_cast<double>(radius) * radius) continue;
                int n = 0;
                for (int lv = 0; lv <= 4; ++lv) n += static_cast<int>(f.count({lv, cx >> lv, cz >> lv}));
                if (n != 1) return false;
            }
        }
        return true;
    }
};

void apply(cv_lod* lod, Seen& s) {
    const cv_lod_event* ev = nullptr;
    const int32_t n = cv_lod_tick(lod, nullptr, &ev);
    for (int32_t i = 0; i < n; ++i) {
        const cv_lod_event& e = ev[i];
        if (e.type == CV_LOD_EV_SHOW || e.type == CV_LOD_EV_UPDATE) s.nodes[{e.level, e.x, e.y, e.z}] = cv_lod_mesh_get(lod, e.mesh)->digest;
        else if (e.type == CV_LOD_EV_HIDE) s.nodes.erase({e.level, e.x, e.y, e.z});
        else if (e.type == CV_LOD_EV_FALLBACK_ON) s.fallback.insert({e.level, e.x, e.z});
        else if (e.type == CV_LOD_EV_FALLBACK_OFF) s.fallback.erase({e.level, e.x, e.z});
    }
}

cv_lod_stats stats_of(cv_lod* lod) {
    cv_lod_stats st{};
    cv_lod_stats_get(lod, &st);
    return st;
}

// Ticks until `done` holds (checked after each tick) or 20 s passed.
bool tick_until(cv_lod* lod, Seen& s, const std::function<bool()>& done) {
    const int64_t end = now_ms() + 20000;
    while (now_ms() < end) {
        apply(lod, s);
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

void settle(cv_lod* lod, Seen& s) {
    int quiet = 0;
    CHECK(tick_until(lod, s, [&] {
        const cv_lod_stats st = stats_of(lod);
        quiet = st.jobs_queued == 0 && st.jobs_running == 0 && st.nodes_dirty == 0 ? quiet + 1 : 0;
        return quiet >= 5;
    }));
}

int32_t node_state(cv_lod* lod, int level, int64_t x, int64_t y, int64_t z, std::vector<uint16_t>* ids = nullptr) {
    std::vector<uint16_t> own(CV_CUBE_CELLS);
    std::vector<uint16_t>& to = ids != nullptr ? *ids : own;
    to.resize(CV_CUBE_CELLS);
    return cv_lod_read_node(lod, level, x, y, z, to.data(), nullptr, nullptr);
}

void note_column(cv_lod* lod, int64_t cx, int64_t cz) {
    const int64_t c[6] = {cx, 0, cz, cx, 1, cz};
    CHECK(cv_lod_note_cubes(lod, c, 2) == CV_OK);
}

void test_new_land() {
    const std::string dir = tmp_dir("new");
    cv_world* w = make_world();
    FakeLand land;
    cv_lod* lod = make_lod(w, dir);
    const cv_lod_source src = source_of(land);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 10, 10, 700);
    Seen s;
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(10, 10, 700));
    std::set<int> levels;
    for (const Foot& f : s.feet()) levels.insert(std::get<0>(f));
    CHECK(levels == (std::set<int>{0, 1, 2, 3}));
    {   // each footprint once, with what its level asks for; the nearest before the farthest
        std::lock_guard<std::mutex> g(land.m);
        std::map<int, uint32_t> flags;
        for (const auto& [cell, x, z, f, d] : land.calls) flags[cell] = f;
        CHECK(flags[1] == 3 && flags[2] == 3 && flags[4] == 1 && flags[8] == 0);
        const size_t tenth = land.calls.size() / 10;
        int32_t first = 0, last = INT32_MAX;
        for (size_t i = 0; i < tenth; ++i) {
            first = std::max(first, std::get<4>(land.calls[i]));
            last = std::min(last, std::get<4>(land.calls[land.calls.size() - 1 - i]));
        }
        CHECK(first < last);
    }
    // One explored column: real cubes in their place, the coarse stack refined, the rest still there.
    explore(w, 5, 5);
    note_column(lod, 5, 5);
    CHECK(cv_lod_wait_idle(lod) == CV_OK);
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(10, 10, 700));
    std::vector<uint16_t> ids;
    CHECK(node_state(lod, 0, 5, 1, 5, &ids) == 1);
    CHECK(node_state(lod, 1, 2, 0, 2, &ids) == 2);
    const int top = ground(5 * 32, 5 * 32) / 2 - 1;
    CHECK(ids[static_cast<size_t>(CV_CELL_INDEX(16, top, 16))] == STONE);   // explored corner
    CHECK(ids[static_cast<size_t>(CV_CELL_INDEX(0, ground(128, 128) / 2 - 1, 0))] == GRASS);
    CHECK(node_state(lod, 1, 1, 0, 1) == 2);
    // All four columns under (1, 2, 2): a real node, and the only kind that is persisted.
    for (const auto& [x, z] : {std::pair{4, 4}, {4, 5}, {5, 4}}) {
        explore(w, x, z);
        note_column(lod, x, z);
    }
    CHECK(cv_lod_wait_idle(lod) == CV_OK);
    CHECK(node_state(lod, 1, 2, 0, 2) == 1 && node_state(lod, 2, 1, 0, 1) == 2);
    CHECK(cv_lod_destroy(lod) == CV_OK);
    cv_store* l1 = cv_store_open((dir + "/l1").c_str());
    CHECK(cv_store_read_cube(l1, 2, 0, 2, nullptr, 0) != 0);
    CHECK(cv_store_read_cube(l1, 1, 0, 1, nullptr, 0) == 0);
    cv_store_close(l1);
    CHECK(!std::filesystem::exists(dir + "/surface") && !std::filesystem::exists(dir + "/l2/r.0.0.0.cvr"));
    cv_world_destroy(w);
    std::filesystem::remove_all(dir);
}

void test_blocked_calls() {
    cv_world* w = make_world();
    FakeLand land;
    for (int64_t x = 0; x < 2; ++x) {
        for (int64_t z = 0; z < 2; ++z) explore(w, x, z);
    }
    cv_lod* lod = make_lod(w, "");
    cv_lod_source src = source_of(land);
    src.threads = 2;
    land.hold = true;
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 32, 32, 200, 1);
    Seen s;
    CHECK(tick_until(lod, s, [&] { return land.wait_inside(2) && s.feet().count({0, 0, 0}) + s.feet().count({1, 0, 0}) != 0; }));
    // An edit reaches the drawn mesh while every call allowed is stuck.
    const auto drawn = [&] {
        uint64_t h = 0;
        for (const auto& [k, d] : s.nodes) h ^= d;
        return h;
    };
    const uint64_t before = drawn();
    for (int x = 0; x < 32; ++x) cv_set(w, x, 60, 3, STONE);
    note_column(lod, 0, 0);
    CHECK(tick_until(lod, s, [&] { return drawn() != before; }));
    {
        std::lock_guard<std::mutex> g(land.m);
        CHECK(land.inside == 2 && land.most == 2);
    }
    CHECK(stats_of(lod).jobs_queued > 0);
    // Closing with calls inside: the host lets them go (refused), then the LOD ends without starting another.
    const size_t asked = land.count();
    std::atomic<bool> closed{false};
    std::thread closer([&] {
        cv_lod_destroy(lod);
        closed = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!closed);
    land.fail = true;
    land.let_go();
    closer.join();
    CHECK(land.count() == asked);
    cv_world_destroy(w);
}

void test_retry() {
    cv_world* w = make_world();
    FakeLand land;
    land.fail = true;
    cv_lod* lod = make_lod(w, "");
    const cv_lod_source src = source_of(land);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 16, 16, 40, 0);
    Seen s;
    const int64_t t0 = now_ms();
    CHECK(tick_until(lod, s, [&] { return stats_of(lod).grids_failing > 0; }));
    CHECK(cv_lod_wait_idle(lod) == CV_OK);   // does not wait for the answers
    CHECK(!s.fallback.empty() && s.nodes.empty());
    settle(lod, s);
    const size_t first = land.count();
    CHECK(tick_until(lod, s, [&] { return now_ms() - t0 > 1500; }));
    CHECK(land.count() == first);            // not asked again so soon
    land.fail = false;
    CHECK(tick_until(lod, s, [&] { return s.fallback.empty(); }));
    CHECK(now_ms() - t0 >= 2000);
    settle(lod, s);
    CHECK(s.covers(16, 16, 40) && stats_of(lod).grids_failing == 0);
    cv_lod_destroy(lod);
    cv_world_destroy(w);
}

// What one source refused is not held against the next: its grids are work at once, and nobody calls that settled.
void test_source_after_failures() {
    cv_world* w = make_world();
    FakeLand bad, good;
    bad.fail = true;
    good.hold = true;
    cv_lod* lod = make_lod(w, "");
    cv_lod_source src = source_of(bad);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 16, 16, 40, 0);
    Seen s;
    CHECK(tick_until(lod, s, [&] { return stats_of(lod).grids_failing > 0; }));
    settle(lod, s);
    CHECK(stats_of(lod).grids_failing > 0);
    src = source_of(good, 0, 2);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    CHECK(good.wait_inside(1));
    apply(lod, s);
    CHECK(stats_of(lod).grids_failing == 0 && stats_of(lod).jobs_queued > 0);
    good.let_go();
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(16, 16, 40));
    cv_lod_destroy(lod);
    cv_world_destroy(w);
}

// A cover prepared for one view and handed over in the tick that takes up the next: nothing stays behind out of reach.
void test_view_overtakes_cover() {
    cv_world* w = make_world();
    FakeLand land;
    cv_lod* lod = make_lod(w, "");
    const cv_lod_source src = source_of(land);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    Seen s;
    for (int turn = 0; turn < 40; ++turn) {   // whether the planner or the tick is first is chance
        look(lod, 0, 0, 400);
        CHECK(cv_lod_wait_idle(lod) == CV_OK);
        apply(lod, s);
        look(lod, 150, 0, 400);
        CHECK(cv_lod_wait_idle(lod) == CV_OK);   // its covers are ready, no tick has taken them
        look(lod, 3000, 0, 400);
        apply(lod, s);
    }
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(3000, 0, 400));
    for (const auto& [level, x, z] : s.feet()) CHECK(((x + 1) << (5 + level)) > 3000 - 400 - 256);   // root footprints are 256 wide
    look(lod, 0, 0, 400);
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(0, 0, 400));
    cv_lod_destroy(lod);
    cv_world_destroy(w);
}

void test_source_changes() {
    cv_world* w = make_world();
    FakeLand land;
    cv_lod* lod = make_lod(w, "");
    cv_lod_source src = source_of(land);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 0, 0, 500);
    Seen s;
    settle(lod, s);
    const auto was = s.nodes;
    size_t asked = land.count();
    // Trees one level further: only level 2 is sampled again, and only its meshes change.
    src.tree_level = 2;
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    settle(lod, s);
    {
        std::lock_guard<std::mutex> g(land.m);
        CHECK(land.calls.size() > asked);
        for (size_t i = asked; i < land.calls.size(); ++i) CHECK(std::get<0>(land.calls[i]) == 4 && std::get<3>(land.calls[i]) == 3);
    }
    CHECK(s.nodes.size() == was.size() && s.covers(0, 0, 500));
    for (const auto& [k, d] : s.nodes) CHECK((was.at(k) != d) == (std::get<0>(k) == 2));
    // The same source again asks nothing; none leaves the host's FALLBACK.
    asked = land.count();
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    settle(lod, s);
    CHECK(land.count() == asked);
    src.generator = nullptr;
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    settle(lod, s);
    CHECK(s.nodes.empty() && !s.fallback.empty() && land.count() == asked);
    cv_generator old = land.table;
    old.lod_surface = nullptr;
    src.generator = &old;
    CHECK(cv_lod_set_source(lod, &src) == CV_ERR_ARG && cv_lod_set_source(lod, nullptr) == CV_ERR_ARG);
    cv_lod_destroy(lod);
    cv_world_destroy(w);
}

void test_kept_grids() {
    const std::string dir = tmp_dir("kept");
    const auto session = [&](FakeLand& land, uint64_t version, uint64_t content, uint32_t flags) {
        cv_world* w = make_world();
        cv_lod* lod = make_lod(w, dir, nullptr, content);
        const cv_lod_source src = source_of(land, flags, version);
        CHECK(cv_lod_set_source(lod, &src) == CV_OK);
        look(lod, 0, 0, 300);
        Seen s;
        settle(lod, s);
        CHECK(s.covers(0, 0, 300) && s.fallback.empty());
        CHECK(node_state(lod, 1, 1, 0, 1) == 2);   // kept, yet still an estimate
        CHECK(cv_lod_flush(lod) == CV_OK && cv_lod_destroy(lod) == CV_OK);
        cv_world_destroy(w);
        return land.count();
    };
    FakeLand a, b, c, d, e;
    CHECK(session(a, 1, 1, CV_LOD_SOURCE_KEEP) > 20);
    CHECK(session(b, 1, 1, CV_LOD_SOURCE_KEEP) == 0);
    CHECK(session(c, 1, 1, 0) > 20);                       // not asked to keep: not read either
    CHECK(session(d, 2, 1, CV_LOD_SOURCE_KEEP) > 20);      // other land
    CHECK(session(e, 2, 7, CV_LOD_SOURCE_KEEP) > 20);      // other content
    std::filesystem::remove_all(dir);
}

void test_remembered_columns() {
    const std::string dir = tmp_dir("remembered");
    FakeLand land;
    const cv_lod_source src = source_of(land);
    {
        cv_world* w = make_world();
        cv_lod* lod = make_lod(w, dir);
        CHECK(cv_lod_set_source(lod, &src) == CV_OK);
        for (int64_t x = -2; x < 0; ++x) {
            for (int64_t z = 0; z < 2; ++z) {
                explore(w, x, z);
                note_column(lod, x, z);
            }
        }
        CHECK(cv_lod_wait_idle(lod) == CV_OK && node_state(lod, 1, -1, 0, 0) == 1);
        CHECK(cv_lod_destroy(lod) == CV_OK);
        cv_world_destroy(w);
    }
    CHECK(std::filesystem::file_size(dir + "/explored.bin") == 12 + 144);
    // A later session of a client without cubes: the saved node, not the generator's.
    cv_world* w = make_world();
    cv_lod* lod = make_lod(w, dir);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 400, 0, 460, 1);
    Seen s;
    settle(lod, s);
    CHECK(s.covers(400, 0, 460) && node_state(lod, 1, -1, 0, 0) == 1);
    std::vector<uint16_t> ids;
    node_state(lod, 1, -1, 0, 0, &ids);
    CHECK(std::count(ids.begin(), ids.end(), GRASS) == 0);
    CHECK(node_state(lod, 1, 0, 0, 0) == 2);
    cv_lod_destroy(lod);
    // Other content: forgotten with the nodes.
    lod = make_lod(w, dir, nullptr, 2);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK && node_state(lod, 1, -1, 0, 0) == 2);
    cv_lod_destroy(lod);
    cv_world_destroy(w);
    std::filesystem::remove_all(dir);
}

// A column record that lists a cube whose owner has not saved it yet (a server and its client share the store).
void test_cubes_saved_late() {
    const std::string dir = tmp_dir("late");
    cv_world* owner = make_world();
    cv_store* cubes = cv_store_open((dir + "/cubes").c_str());
    std::vector<uint8_t> b(size_t{1} << 20);
    const auto save_cube = [&](int64_t x, int64_t y, int64_t z) {
        const int64_t n = cv_cube_encode(owner, x, y, z, CV_PARTS_SAVED, b.data(), static_cast<int64_t>(b.size()));
        CHECK(n > 0 && cv_store_write_cube(cubes, x, y, z, b.data(), n) == CV_OK);
    };
    for (int64_t x = 0; x < 2; ++x) {
        for (int64_t z = 0; z < 2; ++z) {
            explore(owner, x, z);
            const int64_t n = cv_column_encode(owner, x, z, b.data(), static_cast<int64_t>(b.size()));
            CHECK(n > 0 && cv_store_write_column(cubes, x, z, b.data(), n) == CV_OK);
            save_cube(x, 1, z);
            if (x + z > 0) save_cube(x, 0, z);
        }
    }
    cv_world* client = make_world();
    cv_lod* lod = make_lod(client, "", cubes);
    CHECK(node_state(lod, 1, 0, 0, 0) == 0);   // without a source: incomplete
    FakeLand land;
    const cv_lod_source src = source_of(land);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    CHECK(node_state(lod, 1, 0, 0, 0) == 2);   // with one: that cube estimated
    save_cube(0, 0, 0);
    int32_t state = 2;
    for (const int64_t end = now_ms() + 10000; state != 1 && now_ms() < end;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        state = node_state(lod, 1, 0, 0, 0);
    }
    CHECK(state == 1);                          // nobody told it
    cv_lod_destroy(lod);
    cv_world_destroy(client);
    cv_store_close(cubes);
    cv_world_destroy(owner);
    std::filesystem::remove_all(dir);
}

// Everything at once: ticks, edits, moving viewers, changed sources, calls that fail, blocking reads.
void test_storm() {
    const std::string dir = tmp_dir("storm");
    cv_world* w = make_world();
    for (int64_t x = -2; x < 2; ++x) {
        for (int64_t z = -2; z < 2; ++z) explore(w, x, z);
    }
    FakeLand a, b;
    cv_lod* lod = make_lod(w, dir);
    cv_lod_source src = source_of(a, CV_LOD_SOURCE_KEEP);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;
    const auto loop = [&](const std::function<void(int)>& f) {
        threads.emplace_back([&stop, f] {
            for (int i = 0; !stop; ++i) f(i);
        });
    };
    loop([&](int i) {
        cv_set(w, i % 128 - 64, 50 + i % 9, (i * 7) % 128 - 64, (i & 1) != 0 ? STONE : AIR);
        note_column(lod, ((i % 128) - 64) >> 5, (((i * 7) % 128) - 64) >> 5);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    });
    loop([&](int i) {
        look(lod, (i * 13) % 600 - 300, (i * 5) % 400, 300 + i % 3 * 100, i % 4);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    });
    loop([&](int i) {
        cv_lod_source next = source_of(i % 3 == 0 ? b : a, (i & 1) != 0 ? CV_LOD_SOURCE_KEEP : 0u, 1u + static_cast<uint64_t>(i % 2));
        next.tree_level = i % 4;
        if (i % 7 == 6) next.generator = nullptr;
        a.fail = i % 5 == 0;
        CHECK(cv_lod_set_source(lod, &next) == CV_OK);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    });
    loop([&](int i) {
        node_state(lod, i % 4, i % 5 - 2, 0, i % 3 - 1);
        if (i % 50 == 0) cv_lod_flush(lod);
    });
    Seen s;
    for (const int64_t end = now_ms() + 800; now_ms() < end;) apply(lod, s);
    stop = true;
    for (std::thread& t : threads) t.join();
    a.fail = false;
    src = source_of(b, CV_LOD_SOURCE_KEEP, 5);
    CHECK(cv_lod_set_source(lod, &src) == CV_OK);
    look(lod, 0, 0, 400);
    settle(lod, s);
    CHECK(s.fallback.empty() && s.covers(0, 0, 400));
    CHECK(cv_lod_destroy(lod) == CV_OK);
    cv_world_destroy(w);
    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    const char* only = std::getenv("CV_LOD_ONLY");
    struct T {
        const char* name;
        void (*fn)();
    };
    const T tests[] = {
        {"replay", test_replay},           {"shapes", test_shapes},          {"records", test_grid_records},
        {"new_land", test_new_land},       {"blocked", test_blocked_calls},  {"retry", test_retry},
        {"after_failures", test_source_after_failures},
        {"overtaken", test_view_overtakes_cover},
        {"changes", test_source_changes},  {"kept", test_kept_grids},        {"remembered", test_remembered_columns},
        {"late", test_cubes_saved_late},   {"storm", test_storm},
    };
    for (const T& t : tests) {
        if (only != nullptr && std::strstr(t.name, only) == nullptr) continue;
        const int before = g_failures;
        const int64_t t0 = now_ms();
        t.fn();
        std::printf("%-12s %s (%lld ms)\n", t.name, g_failures == before ? "ok" : "FAILED", static_cast<long long>(now_ms() - t0));
        std::fflush(stdout);
    }
    std::printf("voxel_lod_surface: %d checks, %d failures\n", g_checks.load(), g_failures.load());
    return g_failures == 0 ? 0 : 1;
}
