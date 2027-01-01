// The Mason asset registry (mason/assets.h, OpenMason #133): which assets exist, who holds them,
// what each was read from, and when a changed one may replace the old. The host owns the values.

#include "mason/assets.h"

#include "file_watcher.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

thread_local std::string t_error;

int32_t fail(int32_t code, std::string text) {
    t_error = std::move(text);
    return code;
}

// Where a load of an asset stands. Idle = none under way.
enum class Stage { Idle, Queued, Loading, Loaded, Finishing };

struct Listing {
    std::string folder;  // without a trailing '/'
    std::string suffix;
    auto operator<=>(const Listing&) const = default;
};

// What a load read and depends on.
struct Sources {
    std::set<std::string> files;
    std::set<Listing> listings;
    std::set<int64_t> depends;  // each holds one reference
};

struct Type {
    std::string name;
    bool finish;
};

struct Asset {
    int64_t number = 0;
    int32_t type = 0;
    std::string id;
    int32_t refs = 0;

    Stage stage = Stage::Idle;
    bool has_value = false;
    bool failed = false;    // the last load failed
    bool in_round = false;  // part of the reload round under way
    bool stale = false;     // must load again, in the next round
    bool unused = false;    // listed in `unused`
    int32_t revision = 0;   // of the current value
    std::string error;

    Sources current;  // of the current value (after a failure: also of the failed load)
    Sources staged;   // of the load under way

    std::multiset<int64_t> dependents;  // one entry per Sources that names this asset
};

std::string_view folder_of(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}

}  // namespace

struct mas_registry {
    std::mutex mutex;
    std::condition_variable changed;  // a job was queued, a load moved on, or shutdown

    std::vector<Type> types;
    std::unordered_map<int64_t, std::unique_ptr<Asset>> assets;
    std::map<std::pair<int32_t, std::string>, int64_t> by_id;
    int64_t next_number = 1;
    bool closed = false;

    std::deque<int64_t> jobs;  // may name assets that were claimed since: check the stage
    std::deque<mas_event> events;
    std::vector<int64_t> unused;  // went to zero references

    // The round of reloads under way.
    enum class Round { None, Loading, Finishing } round = Round::None;
    std::vector<int64_t> members;  // dependency order once it is finishing
    size_t next_finish = 0;
    bool any_stale = false;
    int64_t rounds = 0;
    int64_t replaced = 0;

    std::unique_ptr<mason::FileWatcher> watcher;

    Asset* get(int64_t number) {
        const auto it = assets.find(number);
        return it == assets.end() ? nullptr : it->second.get();
    }
    bool has_finish(const Asset& a) const { return types[static_cast<size_t>(a.type)].finish; }
};

namespace {

using Lock = std::unique_lock<std::mutex>;

int32_t unknown_asset(int64_t number) { return fail(MAS_ERR_ARG, "no asset " + std::to_string(number)); }

std::string label(const mas_registry& r, const Asset& a) {
    return r.types[static_cast<size_t>(a.type)].name + " '" + a.id + "'";
}

void post(mas_registry& r, int32_t kind, const Asset& a, int32_t revision, bool more = false) {
    r.events.push_back({kind, a.type, a.number, revision, more ? 1 : 0});
}

// Notes an asset nobody holds for dispose_unused.
void look_for_unused(mas_registry& r, Asset& a) {
    if (a.refs == 0 && !a.unused) {
        a.unused = true;
        r.unused.push_back(a.number);
    }
}

void unref(mas_registry& r, Asset& a) {
    a.refs--;
    look_for_unused(r, a);
}

void drop_edges(mas_registry& r, int64_t from, const std::set<int64_t>& to) {
    for (const int64_t number : to) {
        Asset* dep = r.get(number);
        dep->dependents.erase(dep->dependents.find(from));
        unref(r, *dep);
    }
}

void make_stale(mas_registry& r, Asset& a) {
    a.stale = true;
    r.any_stale = true;
}

void queue_load(mas_registry& r, Asset& a) {
    a.stage = Stage::Queued;
    r.jobs.push_back(a.number);
}

// The staged sources become the current ones; the old ones let go of what they held.
void adopt_sources(mas_registry& r, Asset& a) {
    const Sources old = std::exchange(a.current, std::exchange(a.staged, {}));
    drop_edges(r, a.number, old.depends);
}

// After a failure both stay: mending a file of either must bring the asset back.
void merge_sources(mas_registry& r, Asset& a) {
    Sources failed = std::exchange(a.staged, {});
    a.current.files.merge(failed.files);
    a.current.listings.merge(failed.listings);
    a.current.depends.merge(failed.depends);
    drop_edges(r, a.number, failed.depends);  // those it already had
}

// ---- first loads ----------------------------------------------------------------------------------

// A dependency nothing more has to happen to before what uses it may be completed. A reload under
// way does not count when there is a value to go on with.
bool settled(const Asset& a) { return a.has_value || (a.failed && a.stage == Stage::Idle); }

bool dependencies_settled(mas_registry& r, const Asset& a) {
    return std::all_of(a.staged.depends.begin(), a.staged.depends.end(),
                       [&r](int64_t number) { return settled(*r.get(number)); });
}

void end_first_load(Asset& a, bool ok) {
    a.stage = Stage::Idle;
    a.has_value = ok;
    a.failed = !ok;
    if (ok) a.revision = 1;
}

// Completes loaded assets whose dependencies are settled, starting with those that use `start`, and
// whatever that completes in turn.
void settle_dependents(mas_registry& r, int64_t start) {
    std::vector<int64_t> work{start};
    while (!work.empty()) {
        const Asset* done = r.get(work.back());
        work.pop_back();
        const std::set<int64_t> users(done->dependents.begin(), done->dependents.end());
        for (const int64_t number : users) {
            Asset& a = *r.get(number);
            if (a.in_round || a.stage != Stage::Loaded || !dependencies_settled(r, a)) continue;
            if (r.has_finish(a)) {
                a.stage = Stage::Finishing;
                post(r, MAS_EVENT_FINISH, a, 1);
            } else {
                end_first_load(a, true);
                adopt_sources(r, a);
                post(r, MAS_EVENT_READY, a, 1);
                look_for_unused(r, a);  // may have been released while it waited
                work.push_back(number);
            }
        }
    }
}

// `a` finished loading or its finish step.
void complete_first_load(mas_registry& r, Asset& a, std::optional<std::string> error) {
    if (error) {
        a.error = std::move(*error);
        end_first_load(a, false);
        merge_sources(r, a);
        post(r, MAS_EVENT_FAILED, a, 1);
        settle_dependents(r, a.number);
        return;
    }
    if (a.stage == Stage::Loading) {
        a.stage = Stage::Loaded;
        if (!dependencies_settled(r, a)) return;
        if (r.has_finish(a)) {
            a.stage = Stage::Finishing;
            post(r, MAS_EVENT_FINISH, a, 1);
            return;
        }
    }
    a.error.clear();
    end_first_load(a, true);
    adopt_sources(r, a);
    post(r, MAS_EVENT_READY, a, 1);
    settle_dependents(r, a.number);
}

// ---- reload rounds --------------------------------------------------------------------------------

// Everything stale and what depends on it, loaded again together.
void start_round(mas_registry& r) {
    r.any_stale = false;
    std::vector<int64_t> work;
    for (auto& [number, a] : r.assets) {
        if (!a->stale) continue;
        if (a->stage != Stage::Idle) {
            r.any_stale = true;  // its first load is under way: next time
            continue;
        }
        work.push_back(number);
    }
    std::sort(work.begin(), work.end());
    r.members.clear();
    while (!work.empty()) {
        Asset& a = *r.get(work.back());
        work.pop_back();
        if (a.in_round) continue;
        if (a.stage != Stage::Idle) {  // loading for the first time, against the old value
            make_stale(r, a);
            continue;
        }
        a.in_round = true;
        a.stale = false;
        r.members.push_back(a.number);
        work.insert(work.end(), a.dependents.begin(), a.dependents.end());
    }
    if (r.members.empty()) return;
    std::sort(r.members.begin(), r.members.end());
    for (const int64_t number : r.members) queue_load(r, *r.get(number));
    r.round = mas_registry::Round::Loading;
    r.changed.notify_all();
}

// True when every member is loaded or failed and nothing it newly depends on is still under way.
bool round_loaded(mas_registry& r) {
    return std::all_of(r.members.begin(), r.members.end(), [&r](int64_t number) {
        const Asset& a = *r.get(number);
        if (a.stage == Stage::Idle) return true;  // failed
        if (a.stage != Stage::Loaded) return false;
        return std::all_of(a.staged.depends.begin(), a.staged.depends.end(), [&r](int64_t dep) {
            const Asset& d = *r.get(dep);
            return d.in_round || settled(d);
        });
    });
}

// Sorts the members so that each comes after the members it depends on.
void order_members(mas_registry& r) {
    std::vector<int64_t> sorted;
    std::set<int64_t> placed;
    // Depth first with an explicit stack: (asset, dependencies already pushed).
    std::vector<std::pair<int64_t, bool>> stack;
    for (auto it = r.members.rbegin(); it != r.members.rend(); ++it) stack.emplace_back(*it, false);
    while (!stack.empty()) {
        const auto [number, expanded] = stack.back();
        stack.pop_back();
        if (placed.contains(number)) continue;
        if (expanded) {
            placed.insert(number);
            sorted.push_back(number);
            continue;
        }
        stack.emplace_back(number, true);
        for (const int64_t dep : r.get(number)->staged.depends) {
            if (r.get(dep)->in_round && !placed.contains(dep)) stack.emplace_back(dep, false);
        }
    }
    r.members = std::move(sorted);
}

void fail_member(mas_registry& r, Asset& a, std::string error) {
    a.error = std::move(error);
    a.failed = true;
    a.stage = Stage::Idle;
    merge_sources(r, a);
    post(r, MAS_EVENT_FAILED, a, a.revision + 1);
}

// `a` failed after others were loaded against its new value: they fail too.
void fail_users(mas_registry& r, const Asset& a) {
    std::set<int64_t> bad{a.number};
    for (const int64_t number : r.members) {  // dependency order: one pass finds all
        Asset& m = *r.get(number);
        if (m.stage != Stage::Loaded) continue;
        const auto dep = std::find_if(m.staged.depends.begin(), m.staged.depends.end(),
                                      [&bad](int64_t d) { return bad.contains(d); });
        if (dep == m.staged.depends.end()) continue;
        bad.insert(number);
        fail_member(r, m, "its dependency " + label(r, *r.get(*dep)) + " failed: " + r.get(*dep)->error);
    }
}

void land_round(mas_registry& r) {
    std::vector<Asset*> landed;
    std::vector<Asset*> had_value;
    for (const int64_t number : r.members) {
        Asset& a = *r.get(number);
        a.in_round = false;
        if (a.stage != Stage::Loaded) continue;  // failed
        landed.push_back(&a);
        if (a.has_value) had_value.push_back(&a);
        a.stage = Stage::Idle;
        a.has_value = true;
        a.failed = false;
        a.error.clear();
        a.revision++;
    }
    const size_t count = landed.size() * 2 + had_value.size();
    size_t sent = 0;
    for (const Asset* a : landed) post(r, MAS_EVENT_COMMIT, *a, a->revision, ++sent < count);
    for (const Asset* a : landed) post(r, MAS_EVENT_RELOADED, *a, a->revision, ++sent < count);
    for (const Asset* a : had_value) post(r, MAS_EVENT_RETIRE, *a, a->revision - 1, ++sent < count);

    // What came to depend on a member while the round ran was loaded against the old value.
    const std::set<int64_t> members(r.members.begin(), r.members.end());
    for (Asset* a : landed) {
        for (const int64_t user : a->dependents) {
            if (!members.contains(user)) make_stale(r, *r.get(user));
        }
    }
    for (Asset* a : landed) adopt_sources(r, *a);
    for (const int64_t number : r.members) {
        look_for_unused(r, *r.get(number));  // may have been released meanwhile
        settle_dependents(r, number);
    }
    if (!landed.empty()) {
        r.rounds++;
        r.replaced += static_cast<int64_t>(landed.size());
    }
    r.members.clear();
    r.round = mas_registry::Round::None;
    r.changed.notify_all();
}

// Takes the round as far as it goes without the host.
void advance_round(mas_registry& r) {
    using Round = mas_registry::Round;
    if (r.round == Round::Loading) {
        if (!round_loaded(r)) return;
        order_members(r);
        r.next_finish = 0;
        r.round = Round::Finishing;
    }
    while (r.next_finish < r.members.size()) {
        Asset& a = *r.get(r.members[r.next_finish]);
        if (a.stage == Stage::Finishing) return;  // waiting for mas_finish_end
        r.next_finish++;
        if (a.stage == Stage::Loaded && r.has_finish(a)) {
            r.next_finish--;
            a.stage = Stage::Finishing;
            post(r, MAS_EVENT_FINISH, a, a.revision + 1);
            return;
        }
    }
    land_round(r);
}

// ---- unloading ------------------------------------------------------------------------------------

// Lets go of assets nobody holds; what only they held follows in the same call.
void dispose_unused(mas_registry& r) {
    while (!r.unused.empty()) {
        const int64_t number = r.unused.back();
        r.unused.pop_back();
        Asset& a = *r.get(number);
        a.unused = false;
        if (a.refs > 0 || a.in_round) continue;  // held again, or land_round looks at it
        if (a.stage != Stage::Idle && a.stage != Stage::Queued) {
            continue;  // being loaded: the end of the load looks again
        }
        post(r, MAS_EVENT_DISPOSE, a, a.revision);
        drop_edges(r, number, a.current.depends);
        drop_edges(r, number, a.staged.depends);
        r.by_id.erase(r.by_id.find(std::pair(a.type, a.id)));
        r.assets.erase(number);
    }
}

// ---- jobs -----------------------------------------------------------------------------------------

void start_job(Asset& a, mas_job* out) {
    a.stage = Stage::Loading;
    *out = {a.number, a.type, a.in_round ? 1 : 0};
}

Asset* running(mas_registry& r, int64_t job, int32_t& code) {
    Asset* a = r.get(job);
    if (a == nullptr) {
        code = unknown_asset(job);
        return nullptr;
    }
    if (a->stage != Stage::Loading) {
        code = fail(MAS_ERR_STATE, label(r, *a) + " is not being loaded");
        return nullptr;
    }
    return a;
}

// Whether following what `from` depends on leads to `to`. An asset whose load is under way counts
// with what that load named so far; one that only waits for its reload will name them anew.
bool leads_to(mas_registry& r, int64_t from, int64_t to) {
    std::vector<int64_t> work{from};
    std::set<int64_t> seen;
    while (!work.empty()) {
        const int64_t number = work.back();
        work.pop_back();
        if (number == to) return true;
        if (!seen.insert(number).second) continue;
        const Asset& a = *r.get(number);
        if (a.stage == Stage::Queued) continue;
        const Sources& s = a.stage == Stage::Idle ? a.current : a.staged;
        work.insert(work.end(), s.depends.begin(), s.depends.end());
    }
    return false;
}

int64_t find_or_create(mas_registry& r, int32_t type, const char* id) {
    const auto it = r.by_id.find(std::pair<int32_t, std::string>(type, id));
    if (it != r.by_id.end()) return it->second;
    auto made = std::make_unique<Asset>();
    made->number = r.next_number;
    made->type = type;
    made->id = id;
    Asset& a = *made;
    r.by_id.emplace(std::pair(type, a.id), a.number);
    r.assets.emplace(a.number, std::move(made));
    r.next_number++;
    queue_load(r, a);
    r.changed.notify_all();
    return a.number;
}

bool valid_type(const mas_registry& r, int32_t type) {
    return type >= 0 && static_cast<size_t>(type) < r.types.size();
}

template <typename Predicate>
void wait(mas_registry& r, Lock& lock, int32_t timeout_ms, Predicate done) {
    if (timeout_ms < 0) {
        r.changed.wait(lock, done);
    } else {
        r.changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), done);
    }
}

int32_t public_state(const Asset& a) {
    if (a.has_value) return MAS_STATE_READY;
    switch (a.stage) {
        case Stage::Queued: return MAS_STATE_QUEUED;
        case Stage::Loading: return MAS_STATE_LOADING;
        case Stage::Loaded:
        case Stage::Finishing: return MAS_STATE_LOADED;
        case Stage::Idle: break;
    }
    return MAS_STATE_FAILED;
}

// Why the host's step failed. Read before this thread's last error is cleared: that is often the text.
std::optional<std::string> reason(const char* error) {
    return error == nullptr ? std::nullopt : std::optional<std::string>(error);
}

// ---- changes --------------------------------------------------------------------------------------

bool reads(const Sources& s, const std::string& path, bool listing_changed) {
    if (s.files.contains(path)) return true;
    if (!listing_changed) return false;
    return std::any_of(s.listings.begin(), s.listings.end(), [&path](const Listing& l) {
        return folder_of(path) == l.folder && path.ends_with(l.suffix);
    });
}

// Called with the lock held. A linear look at every asset: changes are rare, loads are not, so the
// loads do not pay for an index.
int32_t apply_change(mas_registry& r, const std::string& path, int32_t what) {
    int32_t count = 0;
    for (auto& [number, a] : r.assets) {
        const bool listing_changed = what != MAS_FILE_MODIFIED;
        if (!reads(a->current, path, listing_changed) && !reads(a->staged, path, listing_changed)) continue;
        make_stale(r, *a);
        count++;
    }
    return count;
}

template <typename Body>
auto guarded(Body body) -> decltype(body()) {
    try {
        t_error.clear();
        return body();
    } catch (const std::bad_alloc&) {
        return fail(MAS_ERR_ALLOC, "out of memory");
    } catch (const std::exception& e) {
        return fail(MAS_ERR_STATE, e.what());
    }
}

}  // namespace

extern "C" {

int32_t mas_abi_version(void) { return MAS_ABI_VERSION; }

const char* mas_last_error(void) { return t_error.c_str(); }

mas_registry* mas_create(void) {
    t_error.clear();
    auto* registry = new (std::nothrow) mas_registry;
    if (registry == nullptr) fail(MAS_ERR_ALLOC, "out of memory");
    return registry;
}

void mas_shutdown(mas_registry* registry) {
    if (registry == nullptr) return;
    mason::FileWatcher* watcher = nullptr;
    {
        const std::lock_guard lock(registry->mutex);
        registry->closed = true;
        watcher = registry->watcher.get();
    }
    registry->changed.notify_all();
    if (watcher != nullptr) watcher->stop();  // outside the lock: its report takes it
}

void mas_destroy(mas_registry* registry) {
    if (registry == nullptr) return;
    mas_shutdown(registry);
    delete registry;
}

int32_t mas_type_add(mas_registry* registry, const char* name, int32_t flags) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || name == nullptr || *name == '\0') return fail(MAS_ERR_ARG, "null registry or empty name");
        if ((flags & ~MAS_TYPE_FINISH) != 0) return fail(MAS_ERR_ARG, "unknown type flags");
        const std::lock_guard lock(registry->mutex);
        for (const Type& t : registry->types) {
            if (t.name == name) return fail(MAS_ERR_ARG, std::string("asset type '") + name + "' exists already");
        }
        registry->types.push_back({name, (flags & MAS_TYPE_FINISH) != 0});
        return static_cast<int32_t>(registry->types.size() - 1);
    });
}

int64_t mas_acquire(mas_registry* registry, int32_t type, const char* id) {
    return guarded([&]() -> int64_t {
        if (registry == nullptr || id == nullptr || *id == '\0') return fail(MAS_ERR_ARG, "null registry or empty id");
        const std::lock_guard lock(registry->mutex);
        if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        if (!valid_type(*registry, type)) return fail(MAS_ERR_ARG, "unknown asset type " + std::to_string(type));
        const int64_t number = find_or_create(*registry, type, id);
        registry->get(number)->refs++;
        return number;
    });
}

int32_t mas_release(mas_registry* registry, int64_t asset) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        Asset* a = registry->get(asset);
        if (a == nullptr) return unknown_asset(asset);
        // Dependents' references are theirs to give back.
        if (a->refs <= static_cast<int32_t>(a->dependents.size())) {
            return fail(MAS_ERR_STATE, label(*registry, *a) + " was released more often than acquired");
        }
        unref(*registry, *a);
        return MAS_OK;
    });
}

int64_t mas_find(mas_registry* registry, int32_t type, const char* id) {
    return guarded([&]() -> int64_t {
        if (registry == nullptr || id == nullptr) return fail(MAS_ERR_ARG, "null registry or id");
        const std::lock_guard lock(registry->mutex);
        const auto it = registry->by_id.find(std::pair<int32_t, std::string>(type, id));
        return it == registry->by_id.end() ? 0 : it->second;
    });
}

int32_t mas_state(mas_registry* registry, int64_t asset) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        const Asset* a = registry->get(asset);
        return a == nullptr ? unknown_asset(asset) : public_state(*a);
    });
}

int32_t mas_refs(mas_registry* registry, int64_t asset) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        const Asset* a = registry->get(asset);
        return a == nullptr ? unknown_asset(asset) : a->refs;
    });
}

int32_t mas_wait(mas_registry* registry, int64_t asset, int32_t timeout_ms) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        Lock lock(registry->mutex);
        wait(*registry, lock, timeout_ms, [&] {
            const Asset* a = registry->get(asset);
            return registry->closed || a == nullptr || public_state(*a) >= MAS_STATE_LOADED;
        });
        const Asset* a = registry->get(asset);
        if (a == nullptr) return unknown_asset(asset);
        const int32_t state = public_state(*a);
        if (registry->closed && state < MAS_STATE_LOADED) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        return state;
    });
}

namespace {

// A text of the asset, into the caller's buffer.
int32_t text_of(mas_registry* registry, int64_t asset, std::string Asset::* text, char* out, int32_t capacity) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || capacity < 0 || (out == nullptr && capacity > 0)) {
            return fail(MAS_ERR_ARG, "null registry or buffer");
        }
        const std::lock_guard lock(registry->mutex);
        const Asset* a = registry->get(asset);
        if (a == nullptr) return unknown_asset(asset);
        const std::string& from = a->*text;
        if (capacity > 0) {
            const size_t n = std::min(from.size(), static_cast<size_t>(capacity) - 1);
            std::memcpy(out, from.data(), n);
            out[n] = '\0';
        }
        return static_cast<int32_t>(from.size());
    });
}

}  // namespace

int32_t mas_error(mas_registry* registry, int64_t asset, char* out, int32_t capacity) {
    return text_of(registry, asset, &Asset::error, out, capacity);
}

int32_t mas_id(mas_registry* registry, int64_t asset, char* out, int32_t capacity) {
    return text_of(registry, asset, &Asset::id, out, capacity);
}

int32_t mas_job_next(mas_registry* registry, int32_t timeout_ms, mas_job* out) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || out == nullptr) return fail(MAS_ERR_ARG, "null registry or output");
        Lock lock(registry->mutex);
        const auto drop_taken = [&] {  // claimed by another thread, or disposed
            auto& jobs = registry->jobs;
            while (!jobs.empty()) {
                const Asset* a = registry->get(jobs.front());
                if (a != nullptr && a->stage == Stage::Queued) return;
                jobs.pop_front();
            }
        };
        wait(*registry, lock, timeout_ms, [&] {
            drop_taken();
            return registry->closed || !registry->jobs.empty();
        });
        if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        if (registry->jobs.empty()) return 0;
        Asset& a = *registry->get(registry->jobs.front());
        registry->jobs.pop_front();
        start_job(a, out);
        return 1;
    });
}

int32_t mas_claim(mas_registry* registry, int64_t asset, mas_job* out) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || out == nullptr) return fail(MAS_ERR_ARG, "null registry or output");
        const std::lock_guard lock(registry->mutex);
        if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        Asset* a = registry->get(asset);
        if (a == nullptr) return unknown_asset(asset);
        if (a->stage != Stage::Queued) return 0;
        start_job(*a, out);
        return 1;
    });
}

int32_t mas_job_file(mas_registry* registry, int64_t job, const char* path) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || path == nullptr) return fail(MAS_ERR_ARG, "null registry or path");
        const std::lock_guard lock(registry->mutex);
        int32_t code = MAS_OK;
        if (Asset* a = running(*registry, job, code)) a->staged.files.insert(path);
        return code;
    });
}

int32_t mas_job_list(mas_registry* registry, int64_t job, const char* folder, const char* suffix) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || folder == nullptr || suffix == nullptr) {
            return fail(MAS_ERR_ARG, "null registry, folder or suffix");
        }
        std::string name = folder;
        while (!name.empty() && name.back() == '/') name.pop_back();
        const std::lock_guard lock(registry->mutex);
        int32_t code = MAS_OK;
        if (Asset* a = running(*registry, job, code)) a->staged.listings.insert({std::move(name), suffix});
        return code;
    });
}

int64_t mas_job_depend(mas_registry* registry, int64_t job, int32_t type, const char* id) {
    return guarded([&]() -> int64_t {
        if (registry == nullptr || id == nullptr || *id == '\0') return fail(MAS_ERR_ARG, "null registry or empty id");
        const std::lock_guard lock(registry->mutex);
        int32_t code = MAS_OK;
        Asset* a = running(*registry, job, code);
        if (a == nullptr) return code;
        if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        if (!valid_type(*registry, type)) return fail(MAS_ERR_ARG, "unknown asset type " + std::to_string(type));
        const int64_t number = find_or_create(*registry, type, id);
        Asset& dep = *registry->get(number);
        if (a->staged.depends.contains(number)) return number;
        if (leads_to(*registry, number, job)) {
            return fail(MAS_ERR_CYCLE, label(*registry, *a) + " and " + label(*registry, dep) + " depend on each other");
        }
        a->staged.depends.insert(number);
        dep.dependents.insert(job);
        dep.refs++;
        return number;
    });
}

int32_t mas_job_resolve(mas_registry* registry, int64_t job, int64_t asset, mas_job* out) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || out == nullptr) return fail(MAS_ERR_ARG, "null registry or output");
        Lock lock(registry->mutex);
        int32_t code = MAS_OK;
        const Asset* a = running(*registry, job, code);
        if (a == nullptr) return code;
        if (!a->staged.depends.contains(asset)) {
            return fail(MAS_ERR_ARG, label(*registry, *a) + " did not name asset " + std::to_string(asset));
        }
        Asset& dep = *registry->get(asset);  // held by the job: it stays
        // A first load goes on with the value there is; only the round itself looks at new ones.
        const auto use_current = [&] { return dep.has_value && !(a->in_round && dep.in_round); };
        registry->changed.wait(lock, [&] {
            return registry->closed || use_current() || dep.stage != Stage::Loading;
        });
        if (use_current()) return MAS_USE_CURRENT;
        if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
        switch (dep.stage) {
            case Stage::Queued:
                start_job(dep, out);
                return MAS_RUN_JOB;
            case Stage::Loaded:
            case Stage::Finishing: return MAS_USE_STAGED;
            default: return dep.has_value ? MAS_USE_CURRENT : MAS_NO_VALUE;
        }
    });
}

int32_t mas_job_end(mas_registry* registry, int64_t job, const char* error_text) {
    std::optional<std::string> error = reason(error_text);
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        int32_t code = MAS_OK;
        Asset* a = running(*registry, job, code);
        if (a == nullptr) return code;
        if (!a->in_round) {
            complete_first_load(*registry, *a, std::move(error));
            look_for_unused(*registry, *a);
        } else if (error) {
            fail_member(*registry, *a, std::move(*error));
        } else {
            a->stage = Stage::Loaded;
        }
        registry->changed.notify_all();
        return MAS_OK;
    });
}

int32_t mas_next_event(mas_registry* registry, mas_event* out) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || out == nullptr) return fail(MAS_ERR_ARG, "null registry or output");
        *out = {};
        const std::lock_guard lock(registry->mutex);
        mas_registry& r = *registry;
        if (r.events.empty() && r.round != mas_registry::Round::None) advance_round(r);
        if (r.events.empty()) dispose_unused(r);
        if (r.events.empty() && r.round == mas_registry::Round::None && r.any_stale && !r.closed) start_round(r);
        if (r.events.empty()) return MAS_EVENT_NONE;
        *out = r.events.front();
        r.events.pop_front();
        return out->kind;
    });
}

int32_t mas_finish_end(mas_registry* registry, int64_t asset, const char* error_text) {
    std::optional<std::string> error = reason(error_text);
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        mas_registry& r = *registry;
        Asset* a = r.get(asset);
        if (a == nullptr) return unknown_asset(asset);
        if (a->stage != Stage::Finishing) return fail(MAS_ERR_STATE, label(r, *a) + " is not being finished");
        if (!a->in_round) {
            complete_first_load(r, *a, std::move(error));
            look_for_unused(r, *a);
        } else {
            r.next_finish++;
            if (error) {
                fail_member(r, *a, std::move(*error));
                fail_users(r, *a);
            } else {
                a->stage = Stage::Loaded;
            }
        }
        r.changed.notify_all();
        return MAS_OK;
    });
}

int32_t mas_watch(mas_registry* registry, const char* folder, const char* prefix, int32_t interval_ms) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || folder == nullptr || prefix == nullptr) {
            return fail(MAS_ERR_ARG, "null registry, folder or prefix");
        }
        if (interval_ms < 10) return fail(MAS_ERR_ARG, "the interval must be at least 10 ms");
        mason::FileWatcher* watcher = nullptr;
        {
            const std::lock_guard lock(registry->mutex);
            if (registry->closed) return fail(MAS_ERR_CLOSED, "the registry is shut down");
            if (registry->watcher == nullptr) {
                registry->watcher = std::make_unique<mason::FileWatcher>([registry](const std::vector<mason::FileChange>& changes) {
                    const std::lock_guard guard(registry->mutex);
                    for (const mason::FileChange& c : changes) apply_change(*registry, c.path, c.what);
                });
            }
            watcher = registry->watcher.get();
        }
        // Outside the lock: the first look at a large folder takes a while.
        if (!watcher->add(folder, prefix, interval_ms)) {
            return fail(MAS_ERR_IO, std::string("cannot watch '") + folder + "': no such folder, or not readable");
        }
        return MAS_OK;
    });
}

int32_t mas_changed(mas_registry* registry, const char* path, int32_t what) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || path == nullptr) return fail(MAS_ERR_ARG, "null registry or path");
        if (what < MAS_FILE_MODIFIED || what > MAS_FILE_DELETED) return fail(MAS_ERR_ARG, "unknown kind of change");
        const std::lock_guard lock(registry->mutex);
        return apply_change(*registry, path, what);
    });
}

int32_t mas_reload(mas_registry* registry, int64_t asset) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr) return fail(MAS_ERR_ARG, "null registry");
        const std::lock_guard lock(registry->mutex);
        Asset* a = registry->get(asset);
        if (a == nullptr) return unknown_asset(asset);
        make_stale(*registry, *a);
        return MAS_OK;
    });
}

int32_t mas_get_stats(mas_registry* registry, mas_stats* out) {
    return guarded([&]() -> int32_t {
        if (registry == nullptr || out == nullptr) return fail(MAS_ERR_ARG, "null registry or output");
        *out = {};
        const std::lock_guard lock(registry->mutex);
        for (const auto& [number, a] : registry->assets) {
            out->assets++;
            if (a->has_value) out->ready++;
            if (public_state(*a) == MAS_STATE_FAILED) out->failed++;
            if (a->stage != Stage::Idle) out->loading++;
        }
        if (registry->watcher != nullptr) out->watched = registry->watcher->files();
        out->reloads = registry->rounds;
        out->reloaded = registry->replaced;
        return MAS_OK;
    });
}

}  // extern "C"
