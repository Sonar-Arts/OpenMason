// Plain-assert checks for the Cenda entity model (ce_*): handles and their generations, deferred
// spawn/despawn commits (cancellation, retirement, slot reuse), live order, type descriptors,
// body sync + spatial queries against a brute-force reference (at the origin, in a frame moved to
// +-2^40, and with positions at 2^40 and no rebasing — ABI 2, OpenMason #142), the distance rules,
// the 3D grid, origin moves, keys that aliased under the old int32 XZ key, clip clocks, and spawning
// from other threads. The Java side re-tests the contract through FFM (EntityWorldTest).

#include "cenda/entity.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <thread>
#include <vector>

// The Java binding (engine-core entity.CendaEntities / EntityWorld) hard-codes this layout.
static_assert(sizeof(ce_body) == 112 && offsetof(ce_body, flags) == 52 && offsetof(ce_body, hit_shape) == 56
                  && offsetof(ce_body, hit_yaw) == 60 && offsetof(ce_body, hit_min) == 64
                  && offsetof(ce_body, hit_max) == 76 && offsetof(ce_body, hit_scale) == 88
                  && offsetof(ce_body, hit_lift) == 100,
              "ce_body layout");
static_assert(sizeof(ce_ray_hit) == 16 && offsetof(ce_ray_hit, t) == 8, "ce_ray_hit layout");
// ABI 3: no model yaw offset (models face -Z); flags moved up to 16.
static_assert(sizeof(ce_type_desc) == 20 && offsetof(ce_type_desc, flags) == 16, "ce_type_desc layout");

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr int64_t kFar = int64_t{1} << 40;

ce_type_desc desc(float w, float h, float l, float leg, uint32_t flags = 0u) {
    return ce_type_desc{w, h, l, leg, flags};
}

ce_body make_body(ce_handle h, double x, double y, double z, float w, float hgt, float l, float leg, uint32_t flags) {
    ce_body b{};
    b.handle = h;
    b.x = x;
    b.y = y;
    b.z = z;
    b.width = w;
    b.height = hgt;
    b.length = l;
    b.leg_height = leg;
    b.flags = flags;
    return b;
}

std::vector<ce_handle> commit_all(ce_world* w) {
    std::vector<ce_handle> out(64);
    std::vector<ce_handle> all;
    int32_t n;
    while ((n = ce_commit_spawns(w, out.data(), static_cast<int32_t>(out.size()))) > 0) {
        all.insert(all.end(), out.begin(), out.begin() + n);
    }
    return all;
}

std::vector<ce_handle> despawn_all(ce_world* w) {
    std::vector<ce_handle> out(64);
    int32_t n = ce_commit_despawns(w, out.data(), static_cast<int32_t>(out.size()));
    out.resize(static_cast<size_t>(n));
    return out;
}

std::vector<ce_handle> live(ce_world* w) {
    std::vector<ce_handle> out(static_cast<size_t>(ce_live(w, nullptr, 0)));
    ce_live(w, out.data(), static_cast<int32_t>(out.size()));
    return out;
}

void testLifecycle() {
    ce_world* w = ce_world_create(8);
    ce_type_desc cow = desc(1.1f, 0.4f, 1.3f, 0.62f, 1u);
    check(ce_type_define(w, 3, &cow, "stonebreak:cow") == CE_OK, "define type");
    check(ce_spawn(w, 4, 0u, 0, 0, 0, 0) == 0, "undefined type refuses spawn");
    check(ce_type_define(w, CE_MAX_TYPES, &cow, nullptr) == CE_ERR_ARG, "type id range");

    ce_type_desc got{};
    check(ce_type_get(w, 3, &got) == 1 && got.leg_height == 0.62f && got.length == 1.3f && got.flags == 1u,
          "type descriptor round trip");
    check(std::strcmp(ce_type_model_id(w, 3), "stonebreak:cow") == 0, "model id");
    check(ce_type_get(w, 2, &got) == 0 && ce_type_model_id(w, 2) == nullptr, "undefined type");

    ce_handle a = ce_spawn(w, 3, 1u, 1, 2, 3, 0);
    ce_handle b = ce_spawn(w, 3, 1u, 4, 5, 6, 0);
    ce_handle c = ce_spawn(w, 3, 1u, 7, 8, 9, 0);
    check(a != 0 && b != 0 && c != 0 && a != b, "spawn handles");
    check(ce_state(w, a) == CE_STATE_PENDING, "spawned entity is pending");
    check(ce_count(w, CE_COUNT_PENDING) == 3 && ce_count(w, CE_COUNT_LIVE) == 0, "pending count");
    check(ce_query_all(w, nullptr, nullptr, 0) == 0, "pending entities are not in the world");

    ce_body body{};
    check(ce_body_get(w, a, &body) == 1 && body.width == 1.1f && body.leg_height == 0.62f && body.x == 1.0f,
          "spawn body takes the type's size");

    ce_handle queued[4] = {0, 0, 0, 0};
    check(ce_pending(w, queued, 4) == 3 && queued[0] == a && queued[1] == b && queued[2] == c, "pending listing");
    check(ce_despawn(w, b) == 1, "despawn pending = cancel");
    check(ce_state(w, b) == CE_STATE_NONE, "cancelled entity reads NONE");
    check(ce_despawn(w, b) == 0, "second despawn is a no-op");
    check(ce_pending(w, queued, 4) == 2 && queued[0] == a && queued[1] == c, "cancelled leaves the pending listing");

    ce_handle one[1];
    check(ce_commit_spawns(w, one, 0) == 0 && ce_count(w, CE_COUNT_LIVE) == 0, "cap 0 commits nothing");
    std::vector<ce_handle> added = commit_all(w);
    check(added.size() == 2 && added[0] == a && added[1] == c, "commit in queue order, cancelled skipped");
    check(live(w) == added, "live order = commit order");
    check(ce_state(w, a) == CE_STATE_LIVE, "committed entity is live");

    // Removal during iteration: the despawned entity stays in the world until the commit.
    check(ce_despawn(w, a) == 1 && ce_state(w, a) == CE_STATE_REMOVING, "despawn live -> removing");
    check(ce_despawn(w, a) == 0, "despawn twice queues once");
    check(ce_count(w, CE_COUNT_LIVE) == 2 && ce_count(w, CE_COUNT_REMOVING) == 1, "removing still counted live");
    check(ce_query_all(w, nullptr, nullptr, 0) == 2, "removing entity still answers queries");

    std::vector<ce_handle> removed = despawn_all(w);
    check(removed.size() == 1 && removed[0] == a, "despawn commit reports the entity");
    check(ce_state(w, a) == CE_STATE_RETIRED, "retired until the next despawn commit");
    check(ce_clip_set(w, a, 2, 0u) == CE_OK, "retired handle still has its clip clock");
    check(live(w) == std::vector<ce_handle>{c}, "live order after removal");

    // The retired slot becomes reusable only after the next despawn commit; reuse changes the
    // generation, so the old handle never names the newcomer.
    ce_handle d = ce_spawn(w, 3, 0u, 0, 0, 0, 0);
    check((d & 0xFFFFFFFFull) != (a & 0xFFFFFFFFull), "retired slot not reused yet");
    check(despawn_all(w).empty(), "nothing to despawn");
    check(ce_state(w, a) == CE_STATE_NONE, "retired handle goes stale at the next commit");
    ce_handle e = ce_spawn(w, 3, 0u, 0, 0, 0, 0);
    check((e & 0xFFFFFFFFull) == (a & 0xFFFFFFFFull) && e != a, "slot reused with a new generation");
    check(ce_state(w, a) == CE_STATE_NONE && ce_type_of(w, a) == -1, "old handle stays stale");
    check(ce_clip_set(w, a, 1, 0u) == CE_ERR_STALE && std::isnan(ce_clip_time(w, a)), "stale clip calls fail");
    check(ce_despawn(w, a) == 0, "stale despawn ignored");
    check(ce_state(w, 0) == CE_STATE_NONE && ce_state(w, 0xFFFFFFFF00000001ull) == CE_STATE_NONE, "bogus handles");

    commit_all(w);
    check(live(w) == (std::vector<ce_handle>{c, d, e}), "order after reuse");

    // Stable removal from the middle of a longer list.
    std::vector<ce_handle> many;
    for (int i = 0; i < 10; ++i) {
        many.push_back(ce_spawn(w, 3, 0u, static_cast<float>(i), 0, 0, 0));
    }
    commit_all(w);
    ce_despawn(w, many[7]);
    ce_despawn(w, d);
    ce_despawn(w, many[2]);
    std::vector<ce_handle> gone = despawn_all(w);
    check(gone == (std::vector<ce_handle>{many[7], d, many[2]}), "despawns reported in despawn order");
    std::vector<ce_handle> expect{c, e};
    for (int i = 0; i < 10; ++i) {
        if (i != 2 && i != 7) {
            expect.push_back(many[static_cast<size_t>(i)]);
        }
    }
    check(live(w) == expect, "stable compaction");

    ce_world_destroy(w);
}

struct Ref {
    ce_handle h;
    double x, y, z;
    float w, hgt, l, leg;
    uint32_t flags;
    int32_t type;
};

// origin: the world's frame origin; shift: added to every position (far positions without rebasing).
void testQueriesMatchBruteForce(int64_t ox, int64_t oy, int64_t oz, double shift) {
    ce_world* w = ce_world_create(4);
    check(ce_set_origin(w, ox, oy, oz) == CE_OK, "set origin");
    ce_type_desc t0 = desc(0.6f, 1.8f, 0.6f, 0.0f);
    ce_type_desc t1 = desc(1.1f, 0.4f, 1.3f, 0.62f);
    ce_type_define(w, 0, &t0, nullptr);
    ce_type_define(w, 1, &t1, nullptr);

    std::mt19937 rng(1234u);
    std::uniform_real_distribution<float> pos(-60.0f, 60.0f);
    std::uniform_real_distribution<float> size(0.1f, 3.0f);
    std::vector<Ref> refs;
    for (int i = 0; i < 400; ++i) {
        int32_t type = static_cast<int32_t>(rng() % 2u);
        ce_handle h = ce_spawn(w, type, 0u, 0, 0, 0, 0);
        double rx = shift + pos(rng), ry = -shift + pos(rng) * 0.25, rz = -shift + pos(rng);
        refs.push_back(Ref{h, rx, ry, rz, size(rng), size(rng), size(rng),
                           (rng() % 3u) == 0u ? size(rng) : 0.0f, static_cast<uint32_t>(rng() % 8u), type});
    }
    // A few entities on the bad side of float: they must still be found by unbounded scans.
    refs[5].x = std::numeric_limits<double>::quiet_NaN();
    refs[6].z = kInf;
    commit_all(w);
    std::vector<ce_body> bodies;
    for (const Ref& r : refs) {
        bodies.push_back(make_body(r.h, r.x, r.y, r.z, r.w, r.hgt, r.l, r.leg, r.flags));
    }
    check(ce_sync_bodies(w, bodies.data(), static_cast<int32_t>(bodies.size())) == 400, "sync applies all");

    std::vector<ce_handle> out(512);
    for (int trial = 0; trial < 200; ++trial) {
        double cx = shift + pos(rng), cy = -shift + pos(rng) * 0.25, cz = -shift + pos(rng);
        double r = trial % 50 == 0 ? kInf : size(rng) * 6.0;
        ce_filter f{trial % 3 == 0 ? -1 : static_cast<int32_t>(trial % 2), (trial % 4 == 0) ? 1u : 0u,
                    (trial % 5 == 0) ? 2u : 0u, 0u, refs[static_cast<size_t>(trial)].h};
        auto pass = [&](const Ref& ref) {
            return (f.type_id < 0 || ref.type == f.type_id) && (ref.flags & f.require_flags) == f.require_flags
                   && (ref.flags & f.exclude_flags) == 0u && ref.h != f.exclude;
        };

        std::vector<ce_handle> expect;
        double r2 = r * r;
        for (const Ref& ref : refs) {
            double dx = ref.x - cx, dy = ref.y - cy, dz = ref.z - cz;
            if (pass(ref) && dx * dx + (dy * dy + dz * dz) <= r2) {
                expect.push_back(ref.h);
            }
        }
        int32_t n = ce_query_radius(w, cx, cy, cz, r, &f, out.data(), 512);
        check(std::vector<ce_handle>(out.begin(), out.begin() + n) == expect, "radius query = brute force");

        ce_handle best = 0;
        double bestD = std::numeric_limits<double>::max();
        for (const Ref& ref : refs) {
            double dx = ref.x - cx, dy = ref.y - cy, dz = ref.z - cz;
            double d = std::sqrt(dx * dx + (dy * dy + dz * dz));
            if (pass(ref) && d < bestD) {
                bestD = d;
                best = ref.h;
            }
        }
        double gotD = 0.0;
        check(ce_query_nearest(w, cx, cy, cz, kInf, &f, &gotD) == best && gotD == bestD, "nearest = brute force");

        double box[6] = {cx - 8.0, -kInf, cz - 8.0, cx + 8.0, kInf, cz + 8.0};
        expect.clear();
        for (const Ref& ref : refs) {
            if (pass(ref) && ref.x >= box[0] && ref.x < box[3] && ref.z >= box[2] && ref.z < box[5]) {
                expect.push_back(ref.h);
            }
        }
        n = ce_query_box(w, box, &f, out.data(), 512);
        check(std::vector<ce_handle>(out.begin(), out.begin() + n) == expect, "box query = brute force");

        // A bounded Y range: the 3D grid narrows it.
        double box3[6] = {cx - 8.0, cy - 3.0, cz - 8.0, cx + 8.0, cy + 3.0, cz + 8.0};
        expect.clear();
        for (const Ref& ref : refs) {
            if (pass(ref) && ref.x >= box3[0] && ref.x < box3[3] && ref.y >= box3[1] && ref.y < box3[4]
                && ref.z >= box3[2] && ref.z < box3[5]) {
                expect.push_back(ref.h);
            }
        }
        n = ce_query_box(w, box3, &f, out.data(), 512);
        check(std::vector<ce_handle>(out.begin(), out.begin() + n) == expect, "3D box query = brute force");

        double aabb[6] = {cx - 2.0, cy - 2.0, cz - 2.0, cx + 2.0, cy + 2.0, cz + 2.0};
        expect.clear();
        for (const Ref& ref : refs) {
            bool hit = ref.x - static_cast<double>(ref.w) / 2.0 < aabb[3] && ref.x + static_cast<double>(ref.w) / 2.0 > aabb[0]
                       && ref.y - static_cast<double>(ref.leg) < aabb[4] && ref.y + static_cast<double>(ref.hgt) > aabb[1]
                       && ref.z - static_cast<double>(ref.l) / 2.0 < aabb[5]
                       && ref.z + static_cast<double>(ref.l) / 2.0 > aabb[2];
            if (pass(ref) && hit) {
                expect.push_back(ref.h);
            }
        }
        n = ce_query_aabb(w, aabb, &f, out.data(), 512);
        check(std::vector<ce_handle>(out.begin(), out.begin() + n) == expect, "aabb query = brute force");
    }

    // cap smaller than the result: total is still reported, only cap written.
    ce_handle two[2] = {0, 0};
    int32_t total = ce_query_all(w, nullptr, two, 2);
    check(total == 400 && two[0] == refs[0].h && two[1] == refs[1].h, "cap truncates, total reported");

    // Membership changes rebuild the index without a new sync.
    const double lx = shift + 100.0, ly = -shift, lz = -shift + 100.0;
    ce_handle late = ce_spawn(w, 0, 0u, lx, ly, lz, 0.0f);
    check(ce_query_radius(w, lx, ly, lz, 1.0, nullptr, out.data(), 512) == 0, "pending not found");
    commit_all(w);
    check(ce_query_radius(w, lx, ly, lz, 1.0, nullptr, out.data(), 512) == 1 && out[0] == late,
          "committed entity found at its spawn position");
    ce_despawn(w, late);
    despawn_all(w);
    check(ce_query_radius(w, lx, ly, lz, 1.0, nullptr, out.data(), 512) == 0, "retired not found");

    ce_world_destroy(w);
}

void testNearestTiesAndRadiusBoundary() {
    ce_world* w = ce_world_create(0); // default cell
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    ce_handle first = ce_spawn(w, 0, 0u, 3, 0, 0, 0);
    ce_handle second = ce_spawn(w, 0, 0u, -3, 0, 0, 0);
    commit_all(w);
    check(ce_query_nearest(w, 0, 0, 0, kInf, nullptr, nullptr) == first, "tie goes to the first in live order");
    check(ce_query_nearest(w, 0, 0, 0, 2.0f, nullptr, nullptr) == 0, "max radius bounds nearest");
    ce_handle out[4];
    check(ce_query_radius(w, 0, 0, 0, 3.0f, nullptr, out, 4) == 2, "radius boundary is inclusive");
    check(ce_query_radius(w, 0, 0, 0, std::nextafter(3.0, 0.0), nullptr, out, 4) == 0, "just inside excludes");
    ce_filter onlySecond{-1, 0u, 0u, 0u, first};
    check(ce_query_nearest(w, 0, 0, 0, kInf, &onlySecond, nullptr) == second, "exclude handle");
    ce_world_destroy(w);
}

void testClipClock() {
    ce_world* w = ce_world_create(8);
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    ce_handle h = ce_spawn(w, 0, 0u, 0, 0, 0, 0);
    ce_clip_state st{};
    check(ce_clip_get(w, h, &st) == CE_OK && st.clip == -1 && st.total_time == 0.0f, "fresh clock");

    ce_clip_set(w, h, 1, 0u);
    float total = 0.0f, state = 0.0f;
    for (int i = 0; i < 37; ++i) {
        ce_clip_advance(w, h, 0.05f, 0.05f);
        total += 0.05f;
        state += 0.05f;
    }
    check(ce_clip_time(w, h) == total, "looping clip samples the continuous clock (same float adds)");
    ce_clip_set(w, h, 1, CE_CLIP_ONE_SHOT);
    check(ce_clip_time(w, h) == state, "same clip keeps its state clock; flags still stored");
    ce_clip_set(w, h, 4, CE_CLIP_ONE_SHOT);
    check(ce_clip_time(w, h) == 0.0f, "a new clip restarts the state clock");
    ce_clip_advance(w, h, 0.0f, 0.25f);
    ce_clip_advance(w, h, 0.5f, 0.0f);
    check(ce_clip_time(w, h) == 0.25f, "one-shot samples the state clock");
    ce_clip_get(w, h, &st);
    check(st.total_time == total + 0.5f && st.clip == 4 && st.flags == CE_CLIP_ONE_SHOT, "clock fields");

    ce_clip_state put{7, 0u, 1.5f, 9.0f};
    check(ce_clip_put(w, h, &put) == CE_OK && ce_clip_time(w, h) == 9.0f, "put overwrites the clock");
    ce_world_destroy(w);
}

void testSpawnFromOtherThreads() {
    ce_world* w = ce_world_create(8);
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    constexpr int kThreads = 4;
    constexpr int kEach = 3000; // crosses many 256-slot pages while the owner commits
    std::vector<std::thread> threads;
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([w, i] {
            for (int j = 0; j < kEach; ++j) {
                ce_handle h = ce_spawn(w, 0, 0u, static_cast<float>(i), static_cast<float>(j), 0, 0);
                if (j % 3 == 0) {
                    ce_despawn(w, h);
                }
            }
        });
    }
    size_t committed = 0;
    std::vector<ce_handle> buf(97);
    for (int spin = 0; spin < 200000 && committed < static_cast<size_t>(kThreads * kEach * 2 / 3); ++spin) {
        int32_t n = ce_commit_spawns(w, buf.data(), 97);
        committed += static_cast<size_t>(n);
        ce_query_radius(w, 0, 0, 0, 10.0f, nullptr, nullptr, 0);
    }
    for (std::thread& th : threads) {
        th.join();
    }
    committed += commit_all(w).size();
    // Every third spawn was despawned; a despawn lands either before the commit (cancelled) or
    // after it (REMOVING). Either way none of them may be lost or reported twice.
    size_t removing = static_cast<size_t>(ce_count(w, CE_COUNT_REMOVING));
    check(committed - removing == static_cast<size_t>(kThreads * (kEach - kEach / 3)), "threaded spawn accounting");
    check(static_cast<size_t>(ce_count(w, CE_COUNT_LIVE)) == committed, "live count = committed");
    std::vector<ce_handle> out(static_cast<size_t>(removing) + 1);
    check(static_cast<size_t>(ce_commit_despawns(w, out.data(), static_cast<int32_t>(out.size()))) == removing,
          "late despawns retire");
    ce_world_destroy(w);
}

// The old grid key was (int32 cx, int32 cz): cells 2^32 apart on x or z aliased, and y was not keyed.
void testGridKeysNeverAlias() {
    ce_world* w = ce_world_create(8);
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    const double alias = 8.0 * 4294967296.0; // 2^32 cells of 8
    ce_handle a = ce_spawn(w, 0, 0u, 4.0, 10.0, 4.0, 0);
    ce_handle b = ce_spawn(w, 0, 0u, 4.0 + alias, 10.0, 4.0, 0);
    ce_handle c = ce_spawn(w, 0, 0u, 4.0, -500000.0, 4.0 - alias, 0);
    ce_handle d = ce_spawn(w, 0, 0u, 4.0, 900.0, 4.0, 0); // same column as a, far up
    commit_all(w);
    ce_handle out[8];
    check(ce_query_radius(w, 4.0, 10.0, 4.0, 1.0, nullptr, out, 8) == 1 && out[0] == a, "radius: own cell only");
    check(ce_query_radius(w, 4.0 + alias, 10.0, 4.0, 1.0, nullptr, out, 8) == 1 && out[0] == b, "radius: aliased x");
    check(ce_query_radius(w, 4.0, -500000.0, 4.0 - alias, 1.0, nullptr, out, 8) == 1 && out[0] == c,
          "radius: aliased z, deep y");
    double column[6] = {0.0, -kInf, 0.0, 8.0, kInf, 8.0};
    check(ce_query_box(w, column, nullptr, out, 8) == 2 && out[0] == a && out[1] == d, "unbounded column");
    double low[6] = {0.0, 0.0, 0.0, 8.0, 100.0, 8.0};
    check(ce_query_box(w, low, nullptr, out, 8) == 1 && out[0] == a, "3D cell range");
    ce_world_destroy(w);
}

void set_model(ce_body& b, float x0, float y0, float z0, float x1, float y1, float z1, float scale, float yaw,
               float lift) {
    b.hit_shape = CE_HIT_MODEL;
    b.hit_yaw = yaw;
    b.hit_lift = lift;
    const float lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
    for (int a = 0; a < 3; ++a) {
        b.hit_min[a] = lo[a];
        b.hit_max[a] = hi[a];
        b.hit_scale[a] = scale;
    }
}

bool close(double a, double b) { return std::fabs(a - b) < 1e-5; }

void testHitBoxPlacement() {
    ce_body b = make_body(0, 10.0, 65.0, -4.0, 1.0f, 2.0f, 3.0f, 0.5f, 0u);
    double box[6];
    check(ce_hit_box(&b, box) == CE_OK && box[0] == 9.5 && box[1] == 64.5 && box[2] == -5.5 && box[3] == 10.5
              && box[4] == 67.0 && box[5] == -2.5,
          "no model: the body box");
    // A long-nosed model: 3 ahead (-Z), 1 behind, 0.5 to each side, floating 0.25 off its origin.
    set_model(b, -0.5f, 0.25f, -3.0f, 0.5f, 2.25f, 1.0f, 2.0f, 0.0f, 0.0f);
    ce_hit_box(&b, box);
    check(close(box[0], 9.0) && close(box[1], 64.5) && close(box[2], -10.0) && close(box[3], 11.0)
              && close(box[4], 68.5) && close(box[5], -2.0),
          "model: scaled, standing on the ground plane");
    b.hit_yaw = 90.0f; // rotateY(90) carries -Z onto -X
    b.hit_lift = 1.5f;
    b.yaw = 33.0f; // the body's own yaw does not turn it
    ce_hit_box(&b, box);
    check(close(box[0], 4.0) && close(box[3], 12.0) && close(box[2], -5.0) && close(box[5], -3.0)
              && close(box[1], 66.0) && close(box[4], 70.0),
          "model: turned by hit_yaw, lifted");
    check(ce_hit_box(nullptr, box) == CE_ERR_ARG && ce_hit_box(&b, nullptr) == CE_ERR_ARG, "hit box arguments");
}

// Every ray answer against a plain loop over all boxes, as the hosts did it, while bodies move
// between queries (so a kept index is checked as well as a rebuilt one).
void testRaysMatchBruteForce(int64_t ox, int64_t oy, int64_t oz, double shift) {
    ce_world* w = ce_world_create(4);
    ce_set_origin(w, ox, oy, oz);
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    std::mt19937 rng(99u);
    std::uniform_real_distribution<float> pos(-14.0f, 14.0f);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::vector<ce_body> bodies;
    for (int i = 0; i < 300; ++i) {
        ce_handle h = ce_spawn(w, 0, 0u, 0, 0, 0, 0);
        ce_body b = make_body(h, shift + pos(rng), -shift + pos(rng) * 0.2, shift + pos(rng), 0.2f + unit(rng),
                              0.2f + 2.0f * unit(rng), 0.2f + unit(rng), unit(rng), rng() % 8u);
        if (i % 3 != 0) {
            set_model(b, -unit(rng), unit(rng), -3.0f * unit(rng), unit(rng), 1.0f + unit(rng), unit(rng),
                      0.5f + unit(rng), 360.0f * unit(rng), unit(rng) - 0.5f);
        }
        bodies.push_back(b);
    }
    bodies[7].x = std::numeric_limits<double>::quiet_NaN(); // never hit
    bodies[8].hit_shape = CE_HIT_MODEL;
    bodies[8].hit_max[0] = std::numeric_limits<float>::infinity(); // never hit
    commit_all(w);
    std::vector<ce_ray_hit> out(300);
    int64_t found = 0;
    int32_t several = 0; // rays that entered more than one box: the ones that check the order
    for (int trial = 0; trial < 2000; ++trial) {
        for (size_t i = 0; i < bodies.size(); ++i) { // mostly inside a cell, sometimes across one
            const float step = trial % 5 == 0 ? 3.0f : 0.05f;
            bodies[i].x += (unit(rng) - 0.5f) * step;
            bodies[i].z += (unit(rng) - 0.5f) * step;
            bodies[i].hit_yaw += 7.0f;
        }
        if (trial == 300) {
            set_model(bodies[20], -9.0f, 0.0f, -9.0f, 9.0f, 9.0f, 9.0f, 1.0f, 0.0f, 0.0f); // outgrows every other box
        }
        ce_sync_bodies(w, bodies.data(), static_cast<int32_t>(bodies.size()));
        const double o[3] = {shift + pos(rng), -shift + pos(rng) * 0.2, shift + pos(rng)};
        const double reach = trial % 3 == 0 ? 60.0 : 4.0;
        double d[3] = {(unit(rng) - 0.5) * reach, (unit(rng) - 0.5) * reach * 0.3, (unit(rng) - 0.5) * reach};
        if (trial % 7 == 0) d[trial % 3] = 0.0;
        const float max_t = trial % 11 == 0 ? std::numeric_limits<float>::infinity() : 1.0f;
        const double margin = trial % 2 == 0 ? 0.0 : 0.3;
        ce_filter f{-1, trial % 4 == 0 ? 1u : 0u, trial % 5 == 0 ? 2u : 0u, 0u,
                    bodies[static_cast<size_t>(trial % 300)].handle};
        struct Want {
            float t;
            size_t i;
        };
        std::vector<Want> want;
        for (size_t i = 0; i < bodies.size(); ++i) {
            const ce_body& b = bodies[i];
            if ((b.flags & f.require_flags) != f.require_flags || (b.flags & f.exclude_flags) != 0u
                || b.handle == f.exclude || i == 7 || i == 8) {
                continue;
            }
            double box[6];
            ce_hit_box(&b, box);
            double t0 = 0.0, t1 = std::numeric_limits<double>::max();
            for (int a = 0; a < 3 && t0 <= t1; ++a) {
                const double lo = box[a] - margin, hi = box[a + 3] + margin;
                if (std::fabs(d[a]) < 1e-6) {
                    if (o[a] < lo || o[a] > hi) t1 = -1.0;
                    continue;
                }
                const double p = (lo - o[a]) / d[a], q = (hi - o[a]) / d[a];
                t0 = std::max(t0, std::min(p, q));
                t1 = std::min(t1, std::max(p, q));
            }
            if (t0 <= t1 && static_cast<float>(t0) <= max_t) want.push_back(Want{static_cast<float>(t0), i});
        }
        std::stable_sort(want.begin(), want.end(), [](const Want& a, const Want& b) { return a.t < b.t; });
        const int32_t n = ce_query_ray(w, o, d, max_t, margin, &f, out.data(), 300);
        bool same = n == static_cast<int32_t>(want.size());
        for (int32_t i = 0; same && i < n; ++i) {
            same = out[static_cast<size_t>(i)].handle == bodies[want[static_cast<size_t>(i)].i].handle
                   && out[static_cast<size_t>(i)].t == want[static_cast<size_t>(i)].t;
        }
        check(same, "ray query = brute force");
        ce_ray_hit first{};
        check(ce_query_ray(w, o, d, max_t, margin, &f, &first, 1) == n
                  && (n == 0 || (first.handle == out[0].handle && first.t == out[0].t)),
              "cap 1 answers the nearest");
        found += n;
        several += n > 1 ? 1 : 0;
    }
    check(found > 1000 && several > 200, "the rays hit something");
    ce_world_destroy(w);
}

void testRayRules() {
    ce_world* w = ce_world_create(8);
    ce_type_desc t = desc(1, 1, 1, 0);
    ce_type_define(w, 0, &t, nullptr);
    ce_handle a = ce_spawn(w, 0, 1u, 5.5, 0, 0, 0);
    ce_handle b = ce_spawn(w, 0, 1u, 5.5, 0, 0, 0);
    ce_handle c = ce_spawn(w, 0, 1u, 2.5, 0, 0, 0);
    ce_handle pending = 0;
    commit_all(w);
    pending = ce_spawn(w, 0, 1u, 1.5, 0, 0, 0);
    const double o[3] = {0.0, 0.5, 0.0};
    double d[3] = {10.0, 0.0, 0.0};
    ce_ray_hit out[4];
    check(ce_query_ray(w, o, d, 1.0f, 0.0, nullptr, out, 4) == 3 && out[0].handle == c && out[1].handle == a
              && out[2].handle == b,
          "nearest first, ties in live order, pending entities not in the world");
    check(out[0].t == 0.2f && out[1].t == 0.5f, "t is in units of the direction");
    check(ce_query_ray(w, o, d, 0.2f, 0.0, nullptr, out, 4) == 1, "max_t is inclusive");
    check(ce_query_ray(w, o, d, 0.19f, 0.0, nullptr, out, 4) == 0, "nothing before max_t");
    check(ce_query_ray(w, o, d, 0.19f, 0.5, nullptr, out, 4) == 1 && out[0].t == 0.15f, "margin");
    const double inside[3] = {2.5, 0.5, 0.0};
    const double still[3] = {0.0, 0.0, 0.0};
    check(ce_query_ray(w, inside, still, 1.0f, 0.0, nullptr, out, 4) == 1 && out[0].handle == c && out[0].t == 0.0f,
          "a zero-length segment hits what it is inside");
    ce_filter not_c{-1, 0u, 0u, 0u, c};
    check(ce_query_ray(w, o, d, 1.0f, 0.0, &not_c, out, 1) == 2 && out[0].handle == a, "filter");
    d[1] = std::numeric_limits<double>::quiet_NaN();
    check(ce_query_ray(w, o, d, 1.0f, 0.0, nullptr, out, 4) == 0, "NaN direction hits nothing");
    check(ce_query_ray(nullptr, o, d, 1.0f, 0.0, nullptr, out, 4) == 0, "null world");
    check(pending != 0, "pending spawned");
    ce_world_destroy(w);
}

// Moving the origin shifts stored bodies into the new frame: same absolute places, same answers.
void testOriginMoves() {
    ce_world* w = ce_world_create(8);
    ce_type_desc t = desc(1, 2, 1, 0.5f);
    ce_type_define(w, 0, &t, nullptr);
    ce_handle a = ce_spawn(w, 0, 0u, 1.5, 2.0, 3.5, 0);
    ce_handle p = ce_spawn(w, 0, 0u, 10.0, 0.0, 0.0, 0); // still pending when the origin moves
    std::vector<ce_handle> committed(1);
    check(ce_commit_spawns(w, committed.data(), 1) == 1 && committed[0] == a, "commit one");
    check(ce_query_radius(w, 1.5, 2.0, 3.5, 0.1, nullptr, nullptr, 0) == 1, "found before the move");
    const int64_t o[3] = {-kFar, 4097, kFar + 3};
    check(ce_set_origin(w, o[0], o[1], o[2]) == CE_OK, "move origin");
    int64_t got[3];
    check(ce_get_origin(w, got) == CE_OK && got[0] == o[0] && got[1] == o[1] && got[2] == o[2], "origin read back");
    const double lx = 1.5 - static_cast<double>(o[0]), ly = 2.0 - static_cast<double>(o[1]);
    const double lz = 3.5 - static_cast<double>(o[2]);
    ce_body body{};
    check(ce_body_get(w, a, &body) == 1 && body.x == lx && body.y == ly && body.z == lz, "body shifted");
    ce_handle out[4];
    check(ce_query_radius(w, lx, ly, lz, 0.1, nullptr, out, 4) == 1 && out[0] == a, "found after the move");
    check(ce_query_radius(w, 1.5, 2.0, 3.5, 0.1, nullptr, out, 4) == 0, "not at the old local place");
    double aabb[6] = {lx - 0.25, ly + 1.5, lz - 0.25, lx + 0.25, ly + 1.75, lz + 0.25};
    check(ce_query_aabb(w, aabb, nullptr, out, 4) == 1, "body box in the new frame");
    commit_all(w);
    check(ce_body_get(w, p, &body) == 1 && body.x == 10.0 - static_cast<double>(o[0]), "pending body shifted too");
    double near_d = 0.0;
    check(ce_query_nearest(w, lx, ly, lz, kInf, nullptr, &near_d) == a && near_d == 0.0, "nearest after move");
    ce_world_destroy(w);
}

} // namespace

int main() {
    check(ce_abi_version() == CE_ABI_VERSION, "abi version");
    testLifecycle();
    testQueriesMatchBruteForce(0, 0, 0, 0.0);
    testQueriesMatchBruteForce(kFar, -kFar - 7, -kFar * 3, 0.0);  // rebased far frame
    testQueriesMatchBruteForce(0, 0, 0, static_cast<double>(kFar)); // far positions, origin 0
    testGridKeysNeverAlias();
    testOriginMoves();
    testHitBoxPlacement();
    testRayRules();
    testRaysMatchBruteForce(0, 0, 0, 0.0);
    testRaysMatchBruteForce(kFar, -kFar - 7, -kFar * 3, 0.0);
    testRaysMatchBruteForce(0, 0, 0, static_cast<double>(kFar));
    testNearestTiesAndRadiusBoundary();
    testClipClock();
    testSpawnFromOtherThreads();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("entity_world: ok");
    return 0;
}
