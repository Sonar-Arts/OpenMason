// Mason block stamps (mbs_*, OpenMason #219): fourteen of Stonebreak's meshes, baked, turned, joined and drawn, against
// digests of what the Java it replaced made of them (fixtures/stamp; the full set of 1014 stamps was compared once, bit for
// bit); the rules on small shapes; names, world bindings and the display meshes over a fake GL. Plain CHECKs.

#include "cenda/render.h"
#include "mason/stamp.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#define FAKE_GLAPI __stdcall
#else
#define FAKE_GLAPI
#endif

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

enum { kTop, kBottom, kNorth, kSouth, kEast, kWest };
constexpr int kInterior = 6, kProtruding = 12;  // the first bucket of each kind

// ---- meshes ---------------------------------------------------------------------------------------

struct Mesh {
    std::vector<float> positions, uvs;
    std::vector<int32_t> indices, faces;  // the authored face of each triangle
    std::array<int32_t, 6> sides{0, 1, 2, 3, 4, 5};
    std::vector<int32_t> authored, authored_layers;

    [[nodiscard]] mbs_mesh view() const {
        return {positions.data(), uvs.empty() ? nullptr : uvs.data(), indices.data(), faces.empty() ? nullptr : faces.data(),
                static_cast<int32_t>(positions.size() / 3), static_cast<int32_t>(indices.size())};
    }
    [[nodiscard]] mbs_layers layers() const {
        mbs_layers out{};
        out.authored = authored.data();
        out.authored_layers = authored_layers.data();
        out.authored_count = static_cast<int32_t>(authored.size());
        std::copy(sides.begin(), sides.end(), out.sides);
        return out;
    }
    // A quad (0, 1, 2) (0, 2, 3), its texture the unit square; `reversed` winds it the wrong way round.
    void quad(const std::array<std::array<float, 3>, 4>& corners, int32_t face = 0, bool reversed = false) {
        constexpr float kUv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        const auto first = static_cast<int32_t>(positions.size() / 3);
        for (size_t c = 0; c < 4; c++) {
            positions.insert(positions.end(), corners[c].begin(), corners[c].end());
            uvs.insert(uvs.end(), kUv[c], kUv[c] + 2);
        }
        for (const int32_t c : reversed ? std::array{0, 2, 1, 0, 3, 2} : std::array{0, 1, 2, 0, 2, 3}) {
            indices.push_back(first + c);
        }
        faces.insert(faces.end(), {face, face});
    }
    // Counter-clockwise from outside; `mixed` winds every other side the wrong way, as authored files do.
    void box(float x0, float y0, float z0, float x1, float y1, float z1, int32_t face = 0, bool mixed = false) {
        quad({{{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}, face);
        quad({{{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}}, face, mixed);
        quad({{{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}, face);
        quad({{{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}, face, mixed);
        quad({{{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}, face);
        quad({{{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}, face, mixed);
    }
};

Mesh cube(bool mixed = false) {
    Mesh m;
    m.box(-0.5F, -0.5F, -0.5F, 0.5F, 0.5F, 0.5F, 0, mixed);
    return m;
}

struct Set {
    mbs_set* set = mbs_create();
    Set() = default;
    ~Set() { mbs_destroy(set); }
    Set(const Set&) = delete;
    Set& operator=(const Set&) = delete;

    int32_t bake(const Mesh& m) const {
        const mbs_mesh mesh = m.view();
        const mbs_layers layers = m.layers();
        return mbs_bake(set, &mesh, &layers);
    }
    std::vector<mbs_vertex> vertices(int32_t stamp, std::array<int32_t, MBS_BUCKETS>& counts) const {
        std::vector<mbs_vertex> out(static_cast<size_t>(std::max(0, mbs_vertices(set, stamp, counts.data(), nullptr, 0))));
        CHECK(mbs_vertices(set, stamp, nullptr, out.data(), static_cast<int32_t>(out.size())) == static_cast<int32_t>(out.size()));
        return out;
    }
    std::array<int32_t, MBS_BUCKETS> counts(int32_t stamp) const {
        std::array<int32_t, MBS_BUCKETS> out{};
        vertices(stamp, out);
        return out;
    }
    std::vector<cv_model_quad> quads(int32_t stamp, const mbs_look& look, int32_t* clipped = nullptr) const {
        std::vector<cv_model_quad> out(static_cast<size_t>(std::max(0, mbs_quads(set, stamp, &look, nullptr, 0, clipped))));
        mbs_quads(set, stamp, &look, out.data(), static_cast<int32_t>(out.size()), nullptr);
        return out;
    }
};

constexpr uint32_t kCutout = 2;  // cv_model_quad::flags
constexpr mbs_look kPlain = {0, 0, 1.0F, 0.0F};

// ---- against the recording ------------------------------------------------------------------------

struct Digest {
    uint64_t value = 0xCBF29CE484222325ULL;
    template <typename T>
    void add(const T* data, size_t count) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(data);
        for (size_t i = 0; i < count * sizeof(T); i++) value = (value ^ bytes[i]) * 0x100000001B3ULL;
    }
};

template <typename T>
std::vector<T> words(std::ifstream& in) {
    int32_t n = 0;
    in.read(reinterpret_cast<char*>(&n), 4);
    std::vector<T> out(static_cast<size_t>(n));
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size() * 4));
    return out;
}

void test_recording() {
    std::ifstream in(MASON_STAMP_FIXTURES "/meshes.bin", std::ios::binary);
    std::map<std::string, Mesh> meshes;
    int32_t count = 0;
    in.read(reinterpret_cast<char*>(&count), 4);
    for (int32_t i = 0; i < count && in; i++) {
        int32_t length = 0;
        in.read(reinterpret_cast<char*>(&length), 4);
        std::string name(static_cast<size_t>(length), ' ');
        in.read(name.data(), length);
        Mesh& m = meshes[name];
        m.positions = words<float>(in);
        m.uvs = words<float>(in);
        m.indices = words<int32_t>(in);
        m.faces = words<int32_t>(in);
        const std::vector<int32_t> sides = words<int32_t>(in), pairs = words<int32_t>(in);
        std::copy_n(sides.begin(), 6, m.sides.begin());
        for (size_t p = 0; p < pairs.size(); p += 2) {
            m.authored.push_back(pairs[p]);
            m.authored_layers.push_back(pairs[p + 1]);
        }
    }
    CHECK(in && meshes.size() == 14);
    std::map<std::pair<std::string, std::string>, uint64_t> recorded;
    std::ifstream text(MASON_STAMP_FIXTURES "/digests.txt");
    for (std::string line; std::getline(text, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string name, what, digest;
        std::getline(fields, name, '\t');
        std::getline(fields, what, '\t');
        std::getline(fields, digest);
        recorded[{name, what}] = std::stoull(digest, nullptr, 16);
    }
    const auto same = [&](const std::string& name, const std::string& what, const Digest& now) {
        const auto at = recorded.find({name, what});
        if (at == recorded.end() || at->second != now.value) {
            std::fprintf(stderr, "%s, %s: not what was recorded\n", name.c_str(), what.c_str());
            ++failures;
        }
        if (at != recorded.end()) recorded.erase(at);
    };

    // The looks Stonebreak gives these blocks.
    const std::map<std::string, mbs_look> looks = {{"SNOW", {0, kCutout, 1, 0}},
                                                   {"LIMESTONE_STALAGMITE", {MBS_OPEN_COLUMN, 0, 1, 0}},
                                                   {"hanging", {MBS_OPEN_COLUMN, 0, 1, 0}},
                                                   {"BED", {0, kCutout, 1, 0}},
                                                   {"CYPRESS_SAPLING", {MBS_NEVER_CULL, kCutout, 1, 0}},
                                                   {"SEAWEED", {MBS_NEVER_CULL, kCutout, 1, 0}},
                                                   {"TILLED_DIRT", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"OAK_SLAB", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"BRICK_SLAB", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"OAK_WALL", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"BRICK_WALL", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"upper slab", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"two slabs", {MBS_OPEN_SIDES, 0, 1, 0}},
                                                   {"two walls", {MBS_OPEN_SIDES, 0, 1, 0}}};
    const Set s;
    const auto quads = [&](const std::string& name, const std::string& what, int32_t stamp, const mbs_look& look) {
        const std::vector<cv_model_quad> q = s.quads(stamp, look);
        Digest d;
        d.add(q.data(), q.size());
        same(name, what, d);
    };
    const auto check = [&](const std::string& name, int32_t stamp) {
        std::array<int32_t, MBS_BUCKETS> counts{};
        const std::vector<mbs_vertex> v = s.vertices(stamp, counts);
        const int32_t occludes = mbs_occludes(s.set, stamp);
        Digest d;
        d.add(&occludes, 1);
        d.add(counts.data(), counts.size());
        d.add(v.data(), v.size());
        same(name, "stamp", d);
        const auto look = looks.find(name.substr(0, name.find_first_of("/^")));
        quads(name, "quads", stamp, look == looks.end() ? kPlain : look->second);
    };
    std::map<std::string, int32_t> stamps;
    for (const auto& [name, mesh] : meshes) {
        stamps[name] = s.bake(mesh);
        check(name, stamps[name]);
    }
    check("FURNACE/Lit^EAST", mbs_turn(s.set, stamps["FURNACE/Lit"], 3));
    const int32_t stairs = stamps["OAK_STAIRS/null"];
    check("OAK_STAIRS/^WEST", mbs_turn(s.set, stairs, 1));
    check("OAK_STAIRS/^SOUTH", mbs_turn(s.set, stairs, 2));
    check("OAK_STAIRS/^EAST", mbs_turn(s.set, stairs, -1));
    const int32_t hanging = mbs_flip(s.set, stamps["LIMESTONE_STALAGMITE/Stalagmite2"]);
    check("hanging", hanging);
    check("hanging^WEST", mbs_turn(s.set, hanging, 1));
    const int32_t upper = mbs_other_half(s.set, stamps["BRICK_SLAB/null"], kTop);
    check("upper slab", upper);
    check("two slabs", mbs_join(s.set, stamps["OAK_SLAB/null"], upper));
    const int32_t walls = mbs_join(s.set, stamps["BRICK_WALL/null"], mbs_other_half(s.set, stamps["OAK_WALL/null"], kNorth));
    check("two walls", walls);
    check("two walls^EAST", mbs_turn(s.set, walls, 1));
    for (int n = 1; n <= 8; n++) {
        quads("SNOW/null", "snow" + std::to_string(n), stamps["SNOW/null"],
              {MBS_FLUSH_ONLY, kCutout, static_cast<float>(n) / 8.0F, 0});
    }
    quads("SEAWEED/Stem", "swaying", stamps["SEAWEED/Stem"], {MBS_NEVER_CULL, kCutout, 1, 66});
    for (const char* name : {"GRASS/null", "BED/null", "CYPRESS_SAPLING/null"}) {
        const mbs_mesh mesh = meshes[name].view();
        const mbs_layers layers = meshes[name].layers();
        for (const uint32_t flags : {0U, static_cast<uint32_t>(MBS_ONE_LAYER)}) {
            std::vector<float> v(static_cast<size_t>(mbs_display_vertices(&mesh, &layers, flags, nullptr, 0)) * 6);
            mbs_display_vertices(&mesh, &layers, flags, v.data(), static_cast<int32_t>(v.size() / 6));
            Digest d;
            d.add(v.data(), v.size());
            same(name, flags == 0 ? "display" : "display one layer", d);
        }
    }
    cv_face_tex faces[6];
    CHECK(mbs_face_textures(s.set, stamps["GRASS/null"], 0, faces) == MBS_OK);
    Digest d;
    d.add(faces, 6);
    same("GRASS/null", "faces", d);
    CHECK(recorded.empty());  // everything recorded was compared
}

// ---- the rules -----------------------------------------------------------------------------------

void test_which_way_triangles_face() {
    const Set s;
    const int32_t plain = s.bake(cube()), mixed = s.bake(cube(true));
    const auto counts = s.counts(plain);
    for (size_t b = 0; b < counts.size(); b++) CHECK(counts[b] == (b < 6 ? 6 : 0));
    CHECK(counts == s.counts(mixed));  // whatever the winding
    CHECK(mbs_occludes(s.set, mixed) == 0x3F);
    CHECK(mbs_cube(s.set, plain) == MBS_CUBE && mbs_cube(s.set, mixed) == MBS_CUBE);

    // Parts of a model overlap: a tier on a base, a collar sunk into the tier. Each faces out of its own box.
    Mesh spire;
    spire.box(-0.4F, -0.5F, -0.4F, 0.4F, -0.1F, 0.4F, 0, true);
    spire.box(-0.2F, -0.1F, -0.2F, 0.2F, 0.3F, 0.2F);
    spire.box(-0.25F, 0.0F, -0.25F, 0.25F, 0.06F, 0.25F, 0, true);
    std::array<int32_t, MBS_BUCKETS> n{};
    const std::vector<mbs_vertex> v = s.vertices(s.bake(spire), n);
    for (const mbs_vertex& at : v) {
        for (const int axis : {0, 2}) CHECK(at.normal[axis] == 0 || at.position[axis] * at.normal[axis] > 0);
    }
    CHECK(n[kBottom] == 6);                                               // only the base lies on the floor
    CHECK(n[kInterior + kTop] == 18 && n[kInterior + kBottom] == 12);  // no lid of one was taken for a floor of another

    // A panel within the cell, its two large faces split along mirrored diagonals.
    Mesh panel;
    panel.box(-0.4F, -0.4F, -0.05F, 0.4F, 0.4F, 0.05F);
    const auto p = s.counts(s.bake(panel));
    for (size_t side = 0; side < 6; side++) CHECK(p[side] == 0 && p[kInterior + side] == 6);
    CHECK(mbs_cube(s.set, s.bake(panel)) == 0);
}

void test_protrusions_and_authored_layers() {
    Mesh ore = cube();
    ore.box(-0.1F, 0.4F, -0.1F, 0.1F, 0.6F, 0.1F, 9);   // through the top
    ore.box(0.45F, 0.45F, 0.0F, 0.6F, 0.6F, 0.1F, 11);  // through the edge: either neighbour would show it
    ore.authored = {9, 9, 0};
    ore.authored_layers = {40, 41, 50};  // the last of an id counts; flush faces have their side's whatever their id
    const Set s;
    const int32_t stamp = s.bake(ore);
    std::array<int32_t, MBS_BUCKETS> n{};
    const std::vector<mbs_vertex> v = s.vertices(stamp, n);
    int through_top = 0, others = 0;
    size_t at = 0;
    for (size_t b = 0; b < n.size(); b++) {
        for (int32_t i = 0; i < n[b]; i++, at++) {
            if (b < 6) CHECK(v[at].layer == static_cast<float>(b));
            if (b >= 6 && v[at].position[0] < 0.2F) CHECK(v[at].layer == 41);
            if (b >= 6 && v[at].position[0] > 0.2F) CHECK(v[at].layer == static_cast<float>(b % 6));  // id 11 has none
        }
        if (b >= kProtruding) (b / 6 == 2 + kTop ? through_top : others) += n[b];
    }
    CHECK(through_top > 0 && others > 0);  // the edge box has sides that poke out through one side only
    CHECK(n[kInterior + kTop] == 6);       // its top pokes out through two
    CHECK(mbs_cube(s.set, stamp) == 0);    // and that is no relief any more

    Mesh nugget = cube();
    nugget.box(-0.1F, 0.51F, -0.1F, 0.1F, 0.6F, 0.1F);
    CHECK(mbs_cube(s.set, s.bake(nugget)) == MBS_CUBE_WITH_RELIEF);
}

void test_upright_planes() {
    Mesh cross;
    cross.quad({{{-0.4F, 0.1F, -0.4F}, {0.4F, 0.1F, 0.4F}, {0.4F, 0.6F, 0.4F}, {-0.4F, 0.6F, -0.4F}}});
    cross.quad({{{-0.4F, 0.1F, 0.4F}, {0.4F, 0.1F, -0.4F}, {0.4F, 0.6F, -0.4F}, {-0.4F, 0.6F, 0.4F}}});
    const mbs_mesh upright = cross.view();
    CHECK(mbs_is_upright(&upright) == 1);
    const Set s;
    std::array<int32_t, MBS_BUCKETS> n{};
    float lowest = 1;
    for (const mbs_vertex& v : s.vertices(s.bake(cross), n)) lowest = std::min(lowest, v.position[1]);
    CHECK(lowest == -0.5F);  // it stands on the floor
    cross.quad({{{0, 0, -0.4F}, {0, 0, 0.4F}, {0, 0.5F, 0.4F}, {0, 0.5F, -0.4F}}});
    const mbs_mesh three = cross.view();
    CHECK(mbs_is_upright(&three) == 0);
    Mesh plate;
    plate.quad({{{-0.4F, 0.1F, 0.4F}, {0.4F, 0.1F, 0.4F}, {0.4F, 0.1F, -0.4F}, {-0.4F, 0.1F, -0.4F}}});
    const mbs_mesh flat = plate.view();
    CHECK(mbs_is_upright(&flat) == 0);
}

void test_turns_and_mirrors() {
    const Set s;
    Mesh low;
    low.box(-0.5F, -0.5F, 0.0F, 0.5F, 0.25F, 0.5F);  // stands at the south side
    const int32_t stamp = s.bake(low);
    const auto side_filled = [&](int32_t of) {
        std::set<int> out;
        const auto n = s.counts(of);
        for (int side = 0; side < 6; side++) {
            if (n[static_cast<size_t>(side)] != 0) out.insert(side);
        }
        return out;
    };
    CHECK((side_filled(stamp) == std::set<int>{kBottom, kSouth, kEast, kWest}));
    CHECK((side_filled(mbs_turn(s.set, stamp, 1)) == std::set<int>{kBottom, kEast, kNorth, kSouth}));
    CHECK((side_filled(mbs_turn(s.set, stamp, 2)) == std::set<int>{kBottom, kNorth, kWest, kEast}));
    CHECK(mbs_turn(s.set, stamp, 0) == stamp && mbs_turn(s.set, stamp, -4) == stamp);
    const auto positions = [&](int32_t of) {
        std::array<int32_t, MBS_BUCKETS> n{};
        std::vector<float> out;
        for (const mbs_vertex& v : s.vertices(of, n)) out.insert(out.end(), v.position, v.position + 3);
        return out;
    };
    CHECK(positions(mbs_turn(s.set, mbs_turn(s.set, stamp, 1), 3)) == positions(stamp));
    const int32_t hanging = mbs_flip(s.set, stamp);
    CHECK((side_filled(hanging) == std::set<int>{kTop, kSouth, kEast, kWest}));
    CHECK(positions(mbs_flip(s.set, hanging)) == positions(stamp));
    // Its front faces are still wound counter-clockwise from outside.
    std::array<int32_t, MBS_BUCKETS> n{};
    const std::vector<mbs_vertex> v = s.vertices(hanging, n);
    for (size_t t = 0; t < v.size(); t += 3) {
        float cross = 0;
        for (size_t k = 0; k < 3; k++) {
            const size_t i = (k + 1) % 3, j = (k + 2) % 3;
            cross += v[t].normal[k] * ((v[t + 1].position[i] - v[t].position[i]) * (v[t + 2].position[j] - v[t].position[j])
                                       - (v[t + 1].position[j] - v[t].position[j]) * (v[t + 2].position[i] - v[t].position[i]));
        }
        CHECK(cross > 0);
    }
}

void test_quads() {
    const Set s;
    int32_t clipped = -1;
    CHECK(s.quads(s.bake(cube()), kPlain, &clipped).size() == 6 && clipped == 0);
    Mesh one = cube();
    one.indices.resize(3);  // half of the top
    one.faces.resize(1);
    const std::vector<cv_model_quad> lone = s.quads(s.bake(one), kPlain);
    CHECK(lone.size() == 1 && std::memcmp(lone[0].pos[2], lone[0].pos[3], 12) == 0);

    // A wall seven cells high: cut where a world's range ends, its texture with it.
    Mesh tall;
    tall.quad({{{0, -0.5F, -0.5F}, {0, -0.5F, 0.5F}, {0, 6.5F, 0.5F}, {0, 6.5F, -0.5F}}});
    const std::vector<cv_model_quad> cut = s.quads(s.bake(tall), kPlain, &clipped);
    CHECK(cut.size() == 1 && clipped == 1);
    float top = 0, v = 1;
    for (size_t c = 0; c < 4 && !cut.empty(); c++) {
        top = std::max(top, cut[0].pos[c][1]);
        v = std::min(v, cut[0].uv[c][1]);
        CHECK(cut[0].pos[c][0] == 0.5F);
    }
    CHECK(top == CV_MODEL_CORNER_MAX && std::fabs(v - (1.0F - CV_MODEL_CORNER_MAX / 7.0F)) < 1e-6F);
    Mesh gone;
    gone.box(-0.5F, 6.0F, -0.5F, 0.5F, 7.0F, 0.5F);
    CHECK(s.quads(s.bake(gone), kPlain, &clipped).empty() && clipped == 1);
}

// Which corner of the texture lies where, for each of the eight ways to lay a square on a side.
void test_face_textures() {
    const Set s;
    std::set<int> seen;
    for (int turn = 0; turn < 4; turn++) {
        for (const bool mirrored : {false, true}) {
            Mesh m = cube();
            constexpr float kUv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            for (int c = 0; c < 4; c++) {
                const float* uv = kUv[((mirrored ? 3 - c : c) + turn) % 4];
                std::copy(uv, uv + 2, m.uvs.begin() + (kSouth * 4 + c) * 2);
            }
            m.sides = {1, 2, 3, 70, 5, 6};
            cv_face_tex faces[6];
            CHECK(mbs_face_textures(s.set, s.bake(m), 1, faces) == MBS_OK);
            CHECK(faces[kSouth].layer == 70 && faces[kSouth].flags == CV_FACE_ALPHA_TEST && faces[kNorth].layer == 3);
            seen.insert(faces[kSouth].orientation);
            // Bits 0 and 1: the texture's coordinates at the side's lower left corner, which is the quad's first.
            CHECK((faces[kSouth].orientation & 3) == static_cast<int>(m.uvs[kSouth * 8]) + 2 * static_cast<int>(m.uvs[kSouth * 8 + 1]));
        }
    }
    CHECK(seen.size() == 8);
    cv_face_tex faces[6];
    CHECK(mbs_face_textures(s.set, mbs_empty(s.set), 0, faces) == MBS_ERR_ARG);
}

void test_steps() {
    Mesh stairs;
    stairs.box(-0.5F, -0.5F, -0.5F, 0.5F, 0.0F, 0.5F);
    stairs.box(-0.4F, 0.0F, 0.0F, 0.4F, 0.5F, 0.4F);
    const mbs_mesh mesh = stairs.view();
    mbs_step steps[8];
    CHECK(mbs_steps(&mesh, steps, 8) == 4);
    CHECK(steps[0].top == 0.5F && steps[0].min_z == 0 && steps[0].max_z == 1 && steps[2].top == 1 && steps[2].min_z == 0.5F && std::fabs(steps[2].max_z - 0.9F) < 1e-6F);
}

void test_names() {
    const Set s;
    const int32_t a = s.bake(cube()), b = mbs_turn(s.set, a, 1), nothing = mbs_empty(s.set);
    CHECK(mbs_find(s.set, 7, nullptr) == MBS_NONE);
    CHECK(mbs_put(s.set, 7, nullptr, a) == MBS_OK && mbs_put(s.set, 7, "west", a) == MBS_OK && mbs_put(s.set, 7, "east", b) == MBS_OK);
    CHECK(mbs_put(s.set, 9, nullptr, a) == MBS_OK && mbs_put(s.set, 9, "west", nothing) == MBS_OK);
    CHECK(mbs_put(s.set, 7, "west", b) == MBS_OK && mbs_put(s.set, 7, "west", a) == MBS_OK);  // the last counts
    CHECK(mbs_find(s.set, 7, "west") == a && mbs_find(s.set, 7, "east") == b && mbs_find(s.set, 7, "south") == MBS_NONE);
    char names[32];
    CHECK(mbs_states(s.set, 7, names, sizeof names) == 10 && std::memcmp(names, "west\0east", 10) == 0);
    CHECK(mbs_states(s.set, 8, names, sizeof names) == 0);
    int32_t blocks[4], stamps[4];
    CHECK(mbs_with_state(s.set, "west", blocks, stamps, 4) == 1 && blocks[0] == 9 && stamps[0] == nothing);  // 7's is its own
    CHECK(mbs_with_state(s.set, "north", blocks, stamps, 4) == 0);
    CHECK(mbs_same(s.set, a, s.bake(cube())) == 1 && mbs_same(s.set, a, nothing) == 0);

    CHECK(mbs_put(s.set, 7, nullptr, 99) == MBS_ERR_ARG && std::string(mbs_last_error()) == "no such stamp");
    CHECK(mbs_turn(s.set, -1, 1) == MBS_ERR_ARG && mbs_other_half(s.set, a, 6) == MBS_ERR_ARG);
    Mesh broken = cube();
    broken.indices[4] = 500;
    CHECK(s.bake(broken) == MBS_ERR_ARG);
    CHECK(s.bake(Mesh{}) == MBS_ERR_ARG);
    constexpr int32_t kFaces[6] = {4, 5, 0, 1, 3, 2};
    for (int32_t side = 0; side < 6; side++) CHECK(mbs_cube_face(side) == kFaces[side]);
}

void test_worlds() {
    const cv_world_desc desc = [] {
        cv_world_desc d{};
        d.min_y = -64;
        d.max_y = 64;
        return d;
    }();
    cv_world* world = cv_world_create(&desc);
    CHECK(world != nullptr);
    if (world == nullptr) return;
    std::vector<uint16_t> flags(65536, 0);
    flags[5] = CV_BLOCK_HOST_GEOMETRY | CV_BLOCK_TRANSPARENT;
    flags[6] = CV_BLOCK_CUBE | CV_BLOCK_OPAQUE;
    cv_block_table_set(world, flags.data(), 65536);
    cv_layer_define(world, 1, CV_LAYER_MESHED);
    cv_cube_create(world, 0, 0, 0, 0);
    cv_set(world, 4, 4, 4, 5);
    // A cell without a model is listed for its host to draw.
    const auto unbound = [&] {
        std::vector<cv_host_cell> cells(8);
        std::vector<cv_quad> quads(64);
        cv_mesh_out out{};
        out.opaque = quads.data();
        out.opaque_cap = 64;
        out.host_cells = cells.data();
        out.host_cap = 8;
        CHECK(cv_mesh_cube(world, 0, 0, 0, 0, &out) == CV_OK);
        return out.host_count;
    };
    const Set s;
    const int32_t stamp = s.bake(cube());
    CHECK(unbound() == 1);
    mbs_binding b[3] = {{stamp, 1, 5, 1, 0, kPlain, -9}, {stamp, 2, -1, -1, 0, kPlain, -9}, {MBS_NONE, 2, 5, 1, 3, kPlain, -9}};
    CHECK(mbs_bind(s.set, world, b, 3) == 0 && b[0].result == 0 && b[1].result == 0);
    CHECK(unbound() == 0);
    cv_layer_set(world, 1, 4, 4, 4, 3);
    CHECK(unbound() == 0);  // the model the second only defined
    cv_layer_set(world, 1, 4, 4, 4, 4);
    CHECK(unbound() == 1);

    // A model the world refuses is not bound; the others are.
    Mesh bad = cube();
    bad.uvs[0] = std::numeric_limits<float>::quiet_NaN();
    mbs_binding mixed[2] = {{s.bake(bad), 3, 5, 1, 4, kPlain, 0}, {stamp, 4, 5, 1, 5, kPlain, 0}};
    CHECK(mbs_bind(s.set, world, mixed, 2) == 1 && mixed[0].result == MBS_ERR_WORLD && mixed[1].result == 0);
    CHECK(unbound() == 1);
    cv_layer_set(world, 1, 4, 4, 4, 5);
    CHECK(unbound() == 0);

    mbs_binding away = {MBS_NONE, -1, 5, -1, 0, kPlain, 0};
    CHECK(mbs_bind(s.set, world, &away, 1) == 0 && unbound() == 1);
    CHECK(mbs_bind_faces(s.set, stamp, 0, world, 6) == MBS_OK);
    CHECK(mbs_bind_faces(s.set, mbs_empty(s.set), 0, world, 6) == MBS_ERR_ARG);
    mbs_binding wrong = {stamp, -1, 5, -1, 0, kPlain, 0};
    CHECK(mbs_bind(s.set, world, &wrong, 1) == MBS_ERR_ARG);
    cv_world_destroy(world);
}

// ---- display meshes over a fake GL ------------------------------------------------------------------

struct Fake {
    unsigned next = 100, vertex_array = 7, array_buffer = 8;
    std::map<unsigned, std::vector<unsigned char>> buffers;
    std::map<unsigned, unsigned> elements;  // of a vertex array
    std::map<unsigned, std::array<int, 3>> attributes;  // size, stride, offset
    int drawn = 0;
    unsigned drawn_from = 0;
    std::set<unsigned> deleted;
} fake;

void FAKE_GLAPI fk_gen(int n, unsigned* out) {
    for (int i = 0; i < n; i++) out[i] = fake.next++;
}
void FAKE_GLAPI fk_delete(int n, const unsigned* names) { fake.deleted.insert(names, names + n); }
void FAKE_GLAPI fk_bind_array(unsigned id) { fake.vertex_array = id; }
void FAKE_GLAPI fk_bind_buffer(unsigned target, unsigned id) {
    (target == 0x8893 ? fake.elements[fake.vertex_array] : fake.array_buffer) = id;
}
void FAKE_GLAPI fk_buffer_data(unsigned target, std::ptrdiff_t size, const void* data, unsigned) {
    const auto* at = static_cast<const unsigned char*>(data);
    fake.buffers[target == 0x8893 ? fake.elements[fake.vertex_array] : fake.array_buffer].assign(at, at + size);
}
void FAKE_GLAPI fk_attribute(unsigned index, int size, unsigned type, unsigned char, int stride, const void* offset) {
    CHECK(type == 0x1406);
    fake.attributes[index] = {size, stride, static_cast<int>(reinterpret_cast<std::intptr_t>(offset))};
}
void FAKE_GLAPI fk_draw(unsigned mode, int count, unsigned type, const void*) {
    CHECK(mode == 4 && type == 0x1405);
    fake.drawn = count;
    fake.drawn_from = fake.vertex_array;
}
void FAKE_GLAPI fk_get_integerv(unsigned name, int* out) {
    *out = name == 0x821B ? 4 : name == 0x821C ? 6 : 0;
    if (name == 0x85B5) *out = static_cast<int>(fake.vertex_array);
    if (name == 0x8894) *out = static_cast<int>(fake.array_buffer);
}
void FAKE_GLAPI fk_nothing() {}

template <typename F>
cx_gl_proc proc(F* f) {
    return reinterpret_cast<cx_gl_proc>(f);
}

cx_gl_proc fake_proc(const char* name) {
    static const std::map<std::string, cx_gl_proc> known = {
        {"glGenVertexArrays", proc(&fk_gen)},       {"glGenBuffers", proc(&fk_gen)},
        {"glDeleteVertexArrays", proc(&fk_delete)}, {"glDeleteBuffers", proc(&fk_delete)},
        {"glBindVertexArray", proc(&fk_bind_array)}, {"glBindBuffer", proc(&fk_bind_buffer)},
        {"glBufferData", proc(&fk_buffer_data)},    {"glVertexAttribPointer", proc(&fk_attribute)},
        {"glDrawElements", proc(&fk_draw)},         {"glGetIntegerv", proc(&fk_get_integerv)},
        {"glGetStringi", nullptr},
    };
    const auto at = known.find(name);
    return at != known.end() ? at->second : proc(&fk_nothing);
}

void test_display_without_gl() {
    const int32_t layers[6] = {};
    CHECK(mbs_display_cube(layers) == nullptr && mbs_last_error()[0] != '\0');
}

void test_display() {
    CHECK(cx_gl_load(&fake_proc) == CX_OK);
    const int32_t layers[6] = {10, 11, 12, 13, 14, 15};
    mbs_display* display = mbs_display_cube(layers);
    CHECK(display != nullptr);
    if (display == nullptr) return;
    CHECK(fake.vertex_array == 7 && fake.array_buffer == 8);  // as they were
    CHECK((fake.attributes == std::map<unsigned, std::array<int, 3>>{{0, {3, 24, 0}}, {1, {2, 24, 12}}, {4, {1, 24, 20}}}));
    CHECK(mbs_display_draw(display) == MBS_OK && fake.drawn == 36 && fake.vertex_array == 0);

    std::vector<float> v;
    std::vector<uint32_t> indices;
    for (const auto& [name, bytes] : fake.buffers) {
        if (name == fake.elements[fake.drawn_from]) {
            indices.resize(bytes.size() / 4);
            std::memcpy(indices.data(), bytes.data(), bytes.size());
        } else {
            v.resize(bytes.size() / 4);
            std::memcpy(v.data(), bytes.data(), bytes.size());
        }
    }
    CHECK(v.size() == 24 * 6 && indices.size() == 36);
    // Each side has its layer, lies on its plane, is wound counter-clockwise from outside and shows its texture upright.
    constexpr int kAxis[6] = {1, 1, 2, 2, 0, 0};
    constexpr float kPlane[6] = {0.5F, -0.5F, -0.5F, 0.5F, 0.5F, -0.5F};
    std::vector<int> order;
    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
        const float *a = &v[indices[t] * 6], *b = &v[indices[t + 1] * 6], *c = &v[indices[t + 2] * 6];
        const int side = static_cast<int>(a[5]) - 10;
        CHECK(side >= 0 && side < 6);
        if (side < 0 || side >= 6) continue;
        const int axis = kAxis[side], i = (axis + 1) % 3, j = (axis + 2) % 3;
        for (const float* p : {a, b, c}) {
            CHECK(p[axis] == kPlane[side] && p[5] == a[5]);
            if (axis != 1) CHECK(p[4] == (p[1] > 0 ? 0.0F : 1.0F));
        }
        const float normal = (b[i] - a[i]) * (c[j] - a[j]) - (b[j] - a[j]) * (c[i] - a[i]);
        CHECK(normal * kPlane[side] > 0);
        if (t % 6 == 0) order.push_back(side);
    }
    CHECK((order == std::vector<int>{kNorth, kSouth, kWest, kEast, kTop, kBottom}));  // blended icons show the order

    Mesh wide;
    wide.box(-1, 0, -0.5F, 1, 0.5F, 0.5F);
    const mbs_mesh mesh = wide.view();
    const mbs_layers own = wide.layers();
    float vertices[36 * 6];
    CHECK(mbs_display_vertices(&mesh, &own, 0, vertices, 36) == 36);
    for (size_t i = 0; i < 36; i++) CHECK(std::fabs(vertices[i * 6]) == 0.5F && std::fabs(vertices[i * 6 + 1]) == 0.125F);
    mbs_display* model = mbs_display_model(&mesh, &own, MBS_ONE_LAYER);
    CHECK(model != nullptr && mbs_display_draw(model) == MBS_OK && fake.drawn == 36);
    fake.deleted.clear();
    mbs_display_destroy(model);
    mbs_display_destroy(display);
    CHECK(fake.deleted.size() == 6);
}

}  // namespace

int main() {
    CHECK(mbs_abi_version() == MBS_ABI_VERSION);
    test_recording();
    test_which_way_triangles_face();
    test_protrusions_and_authored_layers();
    test_upright_planes();
    test_turns_and_mirrors();
    test_quads();
    test_face_textures();
    test_steps();
    test_names();
    test_worlds();
    test_display_without_gl();
    test_display();
    if (failures == 0) std::printf("stamp: all passed\n");
    return failures == 0 ? 0 : 1;
}
