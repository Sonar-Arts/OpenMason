// Octree LOD runtime: where unexplored land comes from (voxel_world.h "UNEXPLORED LAND"). Surface grids are wanted by node
// jobs, sampled by the workers nearest first, repeated when the generator had no answer, cached, and kept on disk when the
// host asks for it. Also which columns count as explored. Meshes and cells made of the grids: lod_surface_mesh.cpp.
#include "lod_runtime.hpp"
#include "mesh_internal.hpp"
#include "cv_error.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace cenda::voxel::lod {

namespace {

constexpr int64_t kRetryFirstUs = 2'000'000;
constexpr int64_t kRetryMaxUs = 60'000'000;
constexpr size_t kGridCacheBytes = size_t{48} << 20;

void put32(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void put64(std::vector<uint8_t>& o, uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
uint64_t get(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}
uint32_t get32(const uint8_t* p) { return static_cast<uint32_t>(get(p, 4)); }

constexpr uint32_t kGridMagic = 0x474C5643u;       // "CVLG"
constexpr uint32_t kGridVersion = 1;
constexpr size_t kGridHeader = 36, kColumnBytes = 24, kBoxBytes = 28;
constexpr uint32_t kSurfaceMetaMagic = 0x534C5643u;   // "CVLS"
constexpr uint32_t kExploredMagic = 0x584C5643u;      // "CVLX"
constexpr uint32_t kExploredVersion = 1;
constexpr size_t kExploredRecord = 16 + 128;

thread_local GridAsks* t_asks = nullptr;

uint32_t flags_of(const cv_lod_source& s, int32_t level) {
    return (level <= s.carve_level ? CV_LOD_SURFACE_CARVED : 0u) | (level <= s.tree_level ? CV_LOD_SURFACE_TREES : 0u);
}

GridPtr cached(cv_lod* L, const FootKey& f) {
    std::lock_guard<std::mutex> g(L->src_m);
    const auto it = L->grids.find(f);
    if (it == L->grids.end()) return nullptr;
    L->grid_lru.splice(L->grid_lru.begin(), L->grid_lru, it->second.second);
    return it->second.first;
}

void erase_grid(cv_lod* L, const FootKey& f) {   // src_m held
    const auto it = L->grids.find(f);
    if (it == L->grids.end()) return;
    L->grid_bytes -= it->second.first->bytes();
    L->grid_lru.erase(it->second.second);
    L->grids.erase(it);
}

GridPtr load_grid(cv_lod* L, const FootKey& f, uint32_t flags) {
    if (L->surface_store == nullptr) return nullptr;
    thread_local std::vector<uint8_t> buf(size_t{64} << 10);
    int64_t n = cv_store_read_cube(L->surface_store, f.x, f.level, f.z, buf.data(), static_cast<int64_t>(buf.size()));
    if (CV_IS_NEED(n)) {
        buf.resize(static_cast<size_t>(CV_NEEDED(n)));
        n = cv_store_read_cube(L->surface_store, f.x, f.level, f.z, buf.data(), static_cast<int64_t>(buf.size()));
    }
    if (n == 0) return nullptr;
    auto g = std::make_shared<SurfaceGrid>();
    if (n < 0 || decode_grid(buf.data(), static_cast<size_t>(n), f, *g) != CV_OK) {
        L->corrupt_total.fetch_add(1);
        return nullptr;
    }
    return g->flags == flags ? g : nullptr;
}

// Asks the generator (or the kept grids). Null: no answer now.
GridPtr sample(cv_lod* L, const cv_lod_source& s, const FootKey& f, double distance) {
    const uint32_t flags = flags_of(s, f.level);
    if (GridPtr g = load_grid(L, f, flags)) return g;
    auto g = std::make_shared<SurfaceGrid>();
    g->flags = flags;
    g->columns.resize(kGridColumns);
    g->boxes.resize(256);
    const auto away = static_cast<int32_t>(std::clamp(distance, 0.0, static_cast<double>(1 << 30)));
    for (;;) {
        const auto cap = static_cast<int32_t>(g->boxes.size());
        const int32_t n = s.generator->lod_surface(s.generator->user, node_origin(f.x, f.level), node_origin(f.z, f.level), kEdge,
                                                   1 << f.level, flags, away, g->columns.data(), g->boxes.data(), cap);
        if (n < 0) return nullptr;
        g->boxes.resize(static_cast<size_t>(n));
        if (n <= cap) break;
    }
    const auto lo = static_cast<int32_t>(std::max<int64_t>(L->min_y, INT32_MIN + 1));
    const auto hi = static_cast<int32_t>(std::min<int64_t>(L->max_y, INT32_MAX));
    for (cv_lod_column& c : g->columns) {
        c.top = std::clamp(c.top, lo, hi);
        c.reserved = 0;
    }
    g->boxes.shrink_to_fit();
    measure_surface(*g);
    L->grids_total.fetch_add(1);
    if (L->surface_store != nullptr) {
        std::vector<uint8_t> bytes;
        encode_grid(*g, f, bytes);
        if (cv_store_write_cube(L->surface_store, f.x, f.level, f.z, bytes.data(), static_cast<int64_t>(bytes.size())) != CV_OK) {
            L->errors_total.fetch_add(1);
        }
    }
    return g;
}

// False when the source changed meanwhile and the grid no longer answers what is asked.
bool store_grid(cv_lod* L, const FootKey& f, const GridPtr& g) {
    std::lock_guard<std::mutex> lock(L->src_m);
    if (g->flags != flags_of(L->source, f.level)) return false;
    erase_grid(L, f);
    L->grid_lru.push_front(f);
    L->grids.emplace(f, std::make_pair(g, L->grid_lru.begin()));
    L->grid_bytes += g->bytes();
    while (L->grid_bytes > kGridCacheBytes && L->grid_lru.size() > 1) erase_grid(L, FootKey{L->grid_lru.back()});
    return true;
}

void requeue_locked(cv_lod* L, const ParkedPtr& p) {
    if (p->rebuild) {
        --L->parked_rebuilds;
        if (L->dirty[p->key.level].count(p->key) != 0) L->dirty_q[p->key.level].push_back(p->key);
    } else {
        L->prep_q.push_front(PrepJob{p->key, p->serial});
    }
}

} // namespace

// ---- node jobs ----------------------------------------------------------------------------------------------------
GridAsks::GridAsks() : outer_(t_asks) { t_asks = this; }
GridAsks::~GridAsks() { t_asks = outer_; }

bool grids_missing() { return t_asks != nullptr && !t_asks->missing.empty(); }

GridPtr surface_grid(cv_lod* L, const FootKey& f) {
    if (GridPtr g = cached(L, f)) return g;
    if (t_asks != nullptr) {
        t_asks->missing.push_back(f);
        return nullptr;
    }
    // A blocking call (cv_lod_read_node, cv_lod_build_mesh): asks at once, on this thread.
    {
        std::unique_lock<std::mutex> lk(L->m);
        L->idle_cv.wait(lk, [&] { return !L->source_moving; });
        ++L->sampling;
    }
    cv_lod_source s;
    {
        std::lock_guard<std::mutex> g(L->src_m);
        s = L->source;
    }
    GridPtr g = s.generator == nullptr ? nullptr : sample(L, s, f, 0.0);
    if (g) store_grid(L, f, g);
    {
        std::lock_guard<std::mutex> lk(L->m);
        --L->sampling;
    }
    L->idle_cv.notify_all();
    return g;
}

NodePtr surface_node(cv_lod* L, const NodeKey& k) {
    auto d = std::make_shared<NodeData>();
    const GridPtr g = surface_grid(L, foot_of(k));
    if (g) node_from_surface(*d, k, *g, L->min_y, L->max_y, L->air, L->fill, fluid_id(L));
    else node_uniform(*d, k, L->air, kAir, false);
    return d;
}

uint16_t fluid_id(cv_lod* L) {
    const auto cfg = mesh_config(L->world);
    return cfg->fluids.empty() ? L->air : cfg->fluids.front().desc.fluid_id;
}

// A job that could not go on without `missing`: it is queued again once the last of them is there.
void park_locked(cv_lod* L, const NodeKey& k, uint64_t serial, bool rebuild, std::vector<FootKey>& missing) {
    sort_unique(missing);
    auto p = std::make_shared<Parked>(Parked{k, serial, rebuild, 0});
    if (rebuild) ++L->parked_rebuilds;
    for (const FootKey& f : missing) {
        if (cached(L, f)) continue;
        L->wanted[f].jobs.push_back(p);
        ++p->left;
    }
    if (p->left == 0) requeue_locked(L, p);
    L->work_cv.notify_one();
}

// The nearest grid that is due; prepares nobody asks for any more are given back to the planner.
bool pick_grid_locked(cv_lod* L, FootKey* out, double* distance) {
    const int limit = L->grid_threads > 0 ? L->grid_threads : std::max(1, L->worker_count - 1);
    if (L->sampling >= limit || L->source_moving || L->wanted.empty()) return false;
    const int64_t now = now_us();
    double best = std::numeric_limits<double>::infinity();
    for (auto it = L->wanted.begin(); it != L->wanted.end();) {
        GridWant& w = it->second;
        if (w.running) {
            ++it;
            continue;
        }
        const bool needed = std::any_of(w.jobs.begin(), w.jobs.end(), [&](const ParkedPtr& p) {
            return p->rebuild || L->asked_feet.count(foot_of(p->key)) != 0;
        });
        if (!needed) {
            for (const ParkedPtr& p : w.jobs) {
                if (p->dropped) continue;
                p->dropped = true;
                PrepResult r;
                r.key = p->key;
                r.serial = p->serial;
                r.dropped = true;
                L->done.push_back(std::move(r));
            }
            wake_planner_locked(L);
            it = L->wanted.erase(it);
            continue;
        }
        if (w.retry_us <= now) {
            const double d = L->src_viewers.empty() ? 0.0 : foot_dmin(it->first, L->src_viewers);
            if (d < best) {
                best = d;
                *out = it->first;
            }
        }
        ++it;
    }
    if (!(best < std::numeric_limits<double>::infinity())) return false;
    *distance = best;
    L->wanted[*out].running = true;
    ++L->sampling;
    return true;
}

bool sample_grid(cv_lod* L, const FootKey& f, double distance) {
    cv_lod_source s;
    {
        std::lock_guard<std::mutex> g(L->src_m);
        s = L->source;
    }
    if (s.generator == nullptr) return false;
    const GridPtr g = sample(L, s, f, distance);
    return g != nullptr && (store_grid(L, f, g) || sample_grid(L, f, distance));
}

void grid_done_locked(cv_lod* L, const FootKey& f, bool ok) {
    --L->sampling;
    const auto it = L->wanted.find(f);
    if (it == L->wanted.end()) return;
    GridWant& w = it->second;
    w.running = false;
    if (!ok) {
        const int64_t wait = std::min(kRetryMaxUs, kRetryFirstUs << std::min(w.failures, 5));
        ++w.failures;
        w.retry_us = now_us() + wait;
        wake_retries_locked(L);
        return;
    }
    std::vector<ParkedPtr> jobs = std::move(w.jobs);
    L->wanted.erase(it);
    for (const ParkedPtr& p : jobs) {
        if (--p->left == 0 && !p->dropped) requeue_locked(L, p);
    }
    L->work_cv.notify_all();
}

// Failing grids wait for minutes: nobody waits for them.
bool grids_open_locked(const cv_lod* L) {
    if (L->sampling > 0) return true;
    return std::any_of(L->wanted.begin(), L->wanted.end(), [](const auto& w) { return w.second.failures == 0; });
}

int64_t grids_failing_locked(const cv_lod* L) {
    return std::count_if(L->wanted.begin(), L->wanted.end(), [](const auto& w) { return w.second.failures > 0 && !w.second.running; });
}

void wake_retries_locked(cv_lod* L) {
    const int64_t now = now_us();
    const bool due = std::any_of(L->wanted.begin(), L->wanted.end(), [now](const auto& w) {
        return w.second.failures > 0 && !w.second.running && w.second.retry_us <= now;
    });
    if (due) L->work_cv.notify_all();
}

// ---- explored columns ------------------------------------------------------------------------------------------------
namespace {

std::pair<int64_t, int64_t> region_of(int64_t cx, int64_t cz) { return {cx >> 5, cz >> 5}; }

bool remembered(cv_lod* L, int64_t cx, int64_t cz) {   // src_m held
    const auto it = L->explored_columns.find(region_of(cx, cz));
    return it != L->explored_columns.end() && ((it->second[static_cast<size_t>(cz & 31)] >> (cx & 31)) & 1u) != 0;
}

bool holds_explored(cv_lod* L, const FootKey& f, bool with_remembered) {
    if (f.level == 0) {
        if (column_info(L, f.x, f.z)->generated) return true;
        if (!with_remembered) return false;
        std::lock_guard<std::mutex> g(L->src_m);
        return remembered(L, f.x, f.z);
    }
    const uint64_t version = L->explored_version.load();
    {
        std::lock_guard<std::mutex> g(L->src_m);
        const auto it = L->explored.find(f);
        if (it != L->explored.end()) return it->second;
    }
    bool any = false;
    for (int i = 0; i < 4 && !any; ++i) any = holds_explored(L, foot_child(f, i), with_remembered);
    std::lock_guard<std::mutex> g(L->src_m);
    if (L->explored.size() > (size_t{1} << 17)) L->explored.clear();
    if (L->explored_version.load() == version) L->explored[f] = any;
    return any;
}

} // namespace

// Whether anything under the footprint is known from real cubes. Levels >= 1 also count columns of earlier sessions, whose
// persisted nodes are still there; the cubes themselves are not (level 0).
bool foot_explored(cv_lod* L, const FootKey& f) { return holds_explored(L, f, f.level > 0); }

void column_moved(cv_lod* L, int64_t cx, int64_t cz) {
    std::lock_guard<std::mutex> g(L->src_m);
    L->explored_version.fetch_add(1);
    for (int32_t lv = 1; lv <= L->max_level; ++lv) L->explored.erase(FootKey{lv, cx >> lv, cz >> lv});
}

void remember_column(cv_lod* L, int64_t cx, int64_t cz) {
    if (L->cube_store != nullptr || !L->persist) return;   // the cube store knows its columns itself
    std::lock_guard<std::mutex> g(L->src_m);
    if (remembered(L, cx, cz)) return;
    L->explored_columns[region_of(cx, cz)][static_cast<size_t>(cz & 31)] |= 1u << (cx & 31);
    L->explored_unsaved = true;
}

// "explored.bin": u32 magic "CVLX", u32 version, u32 count, count x (i64 x, z of a 32 x 32 column region, u32 rows[32]).
void save_explored(cv_lod* L) {
    std::vector<uint8_t> o;
    {
        std::lock_guard<std::mutex> g(L->src_m);
        if (!L->explored_unsaved) return;
        L->explored_unsaved = false;
        put32(o, kExploredMagic);
        put32(o, kExploredVersion);
        put32(o, static_cast<uint32_t>(L->explored_columns.size()));
        for (const auto& [region, rows] : L->explored_columns) {
            put64(o, static_cast<uint64_t>(region.first));
            put64(o, static_cast<uint64_t>(region.second));
            for (const uint32_t r : rows) put32(o, r);
        }
    }
    if (!write_file(L, "explored.bin", o)) L->errors_total.fetch_add(1);
}

void load_explored(cv_lod* L) {
    if (!L->persist || L->cube_store != nullptr) return;
    const std::vector<uint8_t> b = read_file(L, "explored.bin");
    if (b.empty()) return;
    if (b.size() < 12 || get32(b.data()) != kExploredMagic || get32(b.data() + 4) != kExploredVersion ||
        b.size() != 12 + size_t{get32(b.data() + 8)} * kExploredRecord) {
        L->corrupt_total.fetch_add(1);
        return;
    }
    std::lock_guard<std::mutex> g(L->src_m);
    for (size_t at = 12; at < b.size(); at += kExploredRecord) {
        auto& rows = L->explored_columns[{static_cast<int64_t>(get(&b[at], 8)), static_cast<int64_t>(get(&b[at + 8], 8))}];
        for (size_t r = 0; r < rows.size(); ++r) rows[r] = get32(&b[at + 16 + 4 * r]);
    }
}

// ---- kept grids ----------------------------------------------------------------------------------------------------------
void encode_grid(const SurfaceGrid& g, const FootKey& f, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(kGridHeader + g.columns.size() * kColumnBytes + g.boxes.size() * kBoxBytes);
    put32(out, kGridMagic);
    put32(out, kGridVersion);
    put32(out, static_cast<uint32_t>(f.level));
    put32(out, g.flags);
    put64(out, static_cast<uint64_t>(f.x));
    put64(out, static_cast<uint64_t>(f.z));
    put32(out, static_cast<uint32_t>(g.boxes.size()));
    for (const cv_lod_column& c : g.columns) {
        for (const int32_t v : {c.top, c.water, c.mouth_floor, c.mouth_water}) put32(out, static_cast<uint32_t>(v));
        put32(out, c.top_id | (static_cast<uint32_t>(c.under_id) << 16));
        put32(out, c.mouth_share | (static_cast<uint32_t>(c.flags) << 8));
    }
    for (const cv_lod_box& b : g.boxes) {
        for (const int32_t v : {b.x0, b.z0, b.x1, b.z1, b.y0, b.y1}) put32(out, static_cast<uint32_t>(v));
        put32(out, b.id | (static_cast<uint32_t>(b.flags) << 16));
    }
}

int32_t decode_grid(const uint8_t* p, size_t n, const FootKey& f, SurfaceGrid& out) {
    if (n < kGridHeader + kGridColumns * kColumnBytes || get32(p) != kGridMagic || get32(p + 4) != kGridVersion ||
        get32(p + 8) != static_cast<uint32_t>(f.level) || get(p + 16, 8) != static_cast<uint64_t>(f.x) ||
        get(p + 24, 8) != static_cast<uint64_t>(f.z)) {
        return CV_ERR_CORRUPT;
    }
    const size_t boxes = get32(p + 32);
    if (n != kGridHeader + kGridColumns * kColumnBytes + boxes * kBoxBytes) return CV_ERR_CORRUPT;
    out = SurfaceGrid{};
    out.flags = get32(p + 12);
    out.columns.resize(kGridColumns);
    out.boxes.resize(boxes);
    p += kGridHeader;
    const auto i32 = [&p] {
        const auto v = static_cast<int32_t>(get32(p));
        p += 4;
        return v;
    };
    for (cv_lod_column& c : out.columns) {
        c = cv_lod_column{};
        c.top = i32();
        c.water = i32();
        c.mouth_floor = i32();
        c.mouth_water = i32();
        const auto ids = static_cast<uint32_t>(i32()), rest = static_cast<uint32_t>(i32());
        c.top_id = static_cast<uint16_t>(ids);
        c.under_id = static_cast<uint16_t>(ids >> 16);
        c.mouth_share = static_cast<uint8_t>(rest);
        c.flags = static_cast<uint8_t>(rest >> 8);
    }
    for (cv_lod_box& b : out.boxes) {
        b.x0 = i32();
        b.z0 = i32();
        b.x1 = i32();
        b.z1 = i32();
        b.y0 = i32();
        b.y1 = i32();
        const auto rest = static_cast<uint32_t>(i32());
        b.id = static_cast<uint16_t>(rest);
        b.flags = static_cast<uint16_t>(rest >> 16);
    }
    measure_surface(out);
    return CV_OK;
}

namespace {

// "surface.meta": u32 magic "CVLS", u32 record version, u64 source version, u64 content version. Another one: start empty.
void open_surface_store(cv_lod* L, uint64_t version) {
    std::vector<uint8_t> want;
    put32(want, kSurfaceMetaMagic);
    put32(want, kGridVersion);
    put64(want, version);
    put64(want, L->content_version);
    if (read_file(L, "surface.meta") != want) {
        std::error_code ec;
        std::filesystem::remove_all(store_path(L) / "surface", ec);
        if (ec || !write_file(L, "surface.meta", want)) {
            L->errors_total.fetch_add(1);
            return;
        }
    }
    L->surface_store = cv_store_open((L->dir + "/surface").c_str());
    if (L->surface_store == nullptr) L->errors_total.fetch_add(1);
}

} // namespace

int32_t close_surface_store(cv_lod* L) {
    const int32_t r = L->surface_store == nullptr ? CV_OK : cv_store_close(L->surface_store);
    L->surface_store = nullptr;
    return r;
}

int32_t set_source(cv_lod* L, const cv_lod_source& next) {
    std::unique_lock<std::mutex> lk(L->m);
    L->idle_cv.wait(lk, [&] { return !L->source_moving; });
    const cv_lod_source old = L->source;
    const bool other = old.generator != next.generator || old.version != next.version || ((old.flags ^ next.flags) & CV_LOD_SOURCE_KEEP) != 0;
    if (other) {   // nobody may still be asking the old generator or writing the old store
        L->source_moving = true;
        L->idle_cv.wait(lk, [&] { return L->sampling == 0; });
        lk.unlock();
        close_surface_store(L);
        if (next.generator != nullptr && L->persist && (next.flags & CV_LOD_SOURCE_KEEP) != 0) open_surface_store(L, next.version);
        lk.lock();
    }
    std::vector<int32_t> levels;
    {
        std::lock_guard<std::mutex> g(L->src_m);
        L->source = next;
        L->has_source.store(next.generator != nullptr);
        for (int32_t lv = 0; lv <= L->max_level; ++lv) {
            if (other || flags_of(old, lv) != flags_of(next, lv)) levels.push_back(lv);
        }
        const auto moved = [&](int32_t lv) { return std::find(levels.begin(), levels.end(), lv) != levels.end(); };
        for (auto it = L->grids.begin(); it != L->grids.end();) {
            const FootKey f = (it++)->first;
            if (moved(f.level)) erase_grid(L, f);
        }
    }
    L->grid_threads = next.threads;
    if (next.generator == nullptr) {   // what waited for a grid goes on without
        for (auto& [f, w] : L->wanted) {
            for (const ParkedPtr& p : w.jobs) {
                if (--p->left == 0 && !p->dropped) requeue_locked(L, p);
            }
        }
        L->wanted.clear();
    }
    L->source_moving = false;
    if (!levels.empty()) {
        // Whatever was made of them is made again; meshes that come out the same stay.
        L->cache.erase_unexplored();
        L->cache0.erase_unexplored();
        for (auto& [f, w] : L->wanted) {   // what the old source refused says nothing about this one
            w.failures = 0;
            w.retry_us = 0;
        }
        L->changed.clear();
        L->changed_overflow = true;
        wake_planner_locked(L);
    }
    L->idle_cv.notify_all();
    L->work_cv.notify_all();
    return CV_OK;
}

} // namespace cenda::voxel::lod
