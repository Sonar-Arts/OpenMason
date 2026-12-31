// A game's assets as typed C++ values over mason/assets.h, which decides what is loaded, by whom and in which order, counts
// references, tracks dependencies and watches files.
//
//     mason::host::Assets assets(mason::host::folders({"assets"}), 2);
//     auto textures = assets.type<Texture>("texture", [](Load& load) { return Texture(load.read(load.id())); },
//                                          [](const std::string& id, Texture& t) { t.upload(); });
//     auto models = assets.type<Model>("model", [=](Load& load) { ... load.require(textures, "/cow.png") ... });
//     mason::host::Asset<Model> cow = assets.acquire(models, "/cow.model");   // loads in the background
//     cow.get();                                                              // waits for it
//     assets.watch("assets", "/");                                            // development builds: hot reload
//     assets.update();                                                        // every frame, on the owner thread
//
// THREADS. The thread that calls update first owns the registry: finish steps and reload listeners run there, and reloads land
// there, all at once. Everything else may be called from any thread, but types and listeners are added before the first asset is
// asked for.
//
// VALUES are shared pointers. One a reload replaced lives until the last holder lets go, so whoever keeps one for longer than a
// frame keeps an old one alive, and a value that must die on the owner thread (GL objects) is held by that thread only.
//
// TWO HOSTS, ONE REGISTRY. A second Assets, or a host in another language, may share the registry of the first: each has its own
// types and values, and their assets may depend on each other and are reloaded together. One of the hosts runs the loop. It takes
// jobs and events with mas_job_next and mas_next_event and passes on what is not its own (`Others`); Assets does so by itself.
// The other hosts have no workers and no update; they get theirs through run and handle.
#pragma once

#include "mason/assets.h"
#include "mason/host/error.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace mason::host {

// Where files are read. Paths begin with '/' and have '/' between names. Called from any thread.
struct AssetSource {
    std::function<std::optional<std::string>(const std::string& path)> read;  // nothing: there is no such file
    // The paths of the files of a folder (not of folders in it) whose names end with the suffix, sorted.
    std::function<std::vector<std::string>(const std::string& folder, const std::string& suffix)> list;
};

// Files in folders; one in an earlier folder stands in front of its namesakes.
inline AssetSource folders(std::vector<std::filesystem::path> roots) {
    namespace fs = std::filesystem;
    const auto in = [](const fs::path& root, std::string_view path) {
        while (path.starts_with('/')) path.remove_prefix(1);
        return root / fs::path(std::u8string(path.begin(), path.end()));
    };
    AssetSource out;
    out.read = [=](const std::string& path) -> std::optional<std::string> {
        for (const fs::path& root : roots) {
            std::error_code none;
            const fs::path file = in(root, path);
            if (!fs::is_regular_file(file, none)) continue;
            std::ifstream stream(file, std::ios::binary);
            std::string bytes{std::istreambuf_iterator<char>(stream), {}};
            if (stream.bad() || !stream.is_open()) throw Error("cannot read " + path);
            return bytes;
        }
        return std::nullopt;
    };
    out.list = [=](const std::string& folder, const std::string& suffix) {
        std::vector<std::string> paths;
        for (const fs::path& root : roots) {
            std::error_code none;
            for (fs::directory_iterator it(in(root, folder), none), end; !none && it != end; it.increment(none)) {
                const std::u8string name = it->path().filename().u8string();
                const std::string text(name.begin(), name.end());
                std::error_code unknown;
                if (text.ends_with(suffix) && it->is_regular_file(unknown)) {
                    paths.push_back(folder + (folder.ends_with('/') ? "" : "/") + text);
                }
            }
        }
        std::sort(paths.begin(), paths.end());
        paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
        return paths;
    };
    return out;
}

class Assets;
class Load;

namespace detail {

struct AssetKind {
    int32_t number = 0;
    std::string name;
    std::function<std::shared_ptr<void>(Load&)> load;
    std::function<void(const std::string& id, void* value)> finish;
    std::vector<std::function<void(const std::string& id, const std::shared_ptr<void>& old, const std::shared_ptr<void>& now)>> listeners;
};

// One asset's C++ side.
struct AssetEntry {
    int64_t number = 0;
    AssetKind* kind = nullptr;
    std::string id;
    std::atomic<bool> ready{false};

    std::mutex mutex;  // for the three below
    std::shared_ptr<void> value;   // set before the registry calls the asset ready
    std::shared_ptr<void> staged;  // what the last reload made, until it lands
    std::shared_ptr<void> old;     // what the last landing replaced, until it is retired

    std::shared_ptr<void> current() {
        const std::lock_guard lock(mutex);
        return value;
    }
    std::shared_ptr<void> newest() {
        const std::lock_guard lock(mutex);
        return staged ? staged : value;
    }
    std::string label() const { return kind->name + " '" + id + "'"; }
};

using AssetEntryPtr = std::shared_ptr<AssetEntry>;

// The load this thread is inside of.
inline thread_local const AssetEntry* loading_asset = nullptr;

}  // namespace detail

// A type of asset, of one Assets. Small; copy it.
template <class T>
class AssetType {
public:
    int32_t number() const { return kind_->number; }
    const std::string& name() const { return kind_->name; }

private:
    friend class Assets;
    friend class Load;
    explicit AssetType(detail::AssetKind* kind) : kind_(kind) {}
    detail::AssetKind* kind_;
};

// A reference to an asset. It must not outlive its Assets, nor be given back after it closed.
template <class T>
class Asset {
public:
    Asset() = default;
    Asset(Asset&& o) noexcept : assets_(std::exchange(o.assets_, nullptr)), entry_(std::move(o.entry_)) {}
    Asset& operator=(Asset&& o) noexcept {
        if (this != &o) {
            release();
            assets_ = std::exchange(o.assets_, nullptr);
            entry_ = std::move(o.entry_);
        }
        return *this;
    }
    ~Asset() { release(); }

    explicit operator bool() const { return entry_ != nullptr; }
    const std::string& id() const { return entry_->id; }
    int64_t number() const { return entry_->number; }

    // The value now; waits for the first one, or loads it on this thread. Throws Error when it failed to load.
    std::shared_ptr<const T> get() const;
    // The value now, or null while there is none.
    std::shared_ptr<const T> get_if_ready() const;
    // Why the last load failed, "" if it did not. After a failed reload the asset keeps its old value.
    std::string error() const;
    void reload() const;
    void release();

private:
    friend class Assets;
    Asset(Assets* assets, detail::AssetEntryPtr entry) : assets_(assets), entry_(std::move(entry)) {}

    Assets* assets_ = nullptr;
    detail::AssetEntryPtr entry_;
};

// An asset of another host of the registry that a load depends on. Its host turns it into a value: Assets::value.
struct Required {
    int64_t asset = 0;
    bool staged = false;  // the value it was just loaded with, which has not landed yet, not the one everybody sees
};

// What a loader works with. Everything it reads through this is what the asset is reloaded for.
class Load {
public:
    const std::string& id() const { return entry_.id; }

    // Throws Error when there is no such file.
    std::string read(const std::string& path);
    std::optional<std::string> read_if_exists(const std::string& path);
    std::vector<std::string> list(const std::string& folder, const std::string& suffix);

    // Another asset's value, which this one depends on from now on. Throws Error when it failed to load, or needs this one.
    template <class D>
    std::shared_ptr<const D> require(const AssetType<D>& type, const std::string& id);
    // Lets it load in the background already: call it for all before requiring one after the other.
    template <class D>
    void prepare(const AssetType<D>& type, const std::string& id);
    // The same for an asset of another host of the registry, whose type this one knows by its number only.
    Required require(int32_t type, const std::string& id);

private:
    friend class Assets;
    Load(Assets& assets, detail::AssetEntry& entry) : assets_(assets), entry_(entry) {}

    Assets& assets_;
    detail::AssetEntry& entry_;
};

class Assets {
public:
    // What to do with the registry's other hosts. Unset: there are none.
    struct Others {
        std::function<void(const mas_job&)> run;      // a job of a type that is not of this Assets
        std::function<void(const mas_event&)> handle; // an event of one
        std::function<void()> update;                 // of the host that runs the loop, for an Assets that does not
    };

    // workers: threads that load in the background; 0 = everything loads in get and update.
    explicit Assets(AssetSource source, int workers = 2, std::function<void(const std::string&)> warn = {})
        : source_(std::move(source)), warn_(with_default(std::move(warn))), registry_(mas_create()), loop_(true) {
        if (registry_ == nullptr) throw Error("mas_create: out of memory");
        workerless_ = workers <= 0;
        for (int i = 0; i < workers; i++) workers_.emplace_back([this] { work(); });
    }

    // Over the registry of another host, which runs the loop and outlives this.
    Assets(mas_registry* shared, AssetSource source, Others others, std::function<void(const std::string&)> warn = {})
        : source_(std::move(source)), warn_(with_default(std::move(warn))), registry_(shared), loop_(false), others_(std::move(others)) {}

    Assets(const Assets&) = delete;
    Assets& operator=(const Assets&) = delete;

    // On the owner thread, with no other thread inside a call. Drops every value.
    ~Assets() {
        if (!loop_) return;
        mas_shutdown(registry_);
        for (std::thread& worker : workers_) worker.join();
        mas_destroy(registry_);
    }

    mas_registry* registry() const { return registry_; }

    // Before the first asset is asked for.
    void set_others(Others others) { others_ = std::move(others); }

    // ---- types and assets --------------------------------------------------------------------------------------------------

    // Registers a type. `load` returns the value (a T or a std::shared_ptr<T>) or throws. `finish`, if there is one, completes it on the
    // owner thread (GL uploads), once everything it depends on is ready.
    template <class T, class Loader>
    AssetType<T> type(const std::string& name, Loader load, std::function<void(const std::string& id, T& value)> finish = {}) {
        auto kind = std::make_unique<detail::AssetKind>();
        kind->name = name;
        kind->load = [load = std::move(load)](Load& from) -> std::shared_ptr<void> {
            if constexpr (std::is_convertible_v<decltype(load(from)), std::shared_ptr<T>>) {
                return std::shared_ptr<T>(load(from));
            } else {
                return std::make_shared<T>(load(from));
            }
        };
        if (finish) kind->finish = [finish](const std::string& id, void* value) { finish(id, *static_cast<T*>(value)); };
        kind->number = static_cast<int32_t>(check(mas_type_add(registry_, name.c_str(), finish ? MAS_TYPE_FINISH : 0)));
        detail::AssetKind* added = kind.get();
        const std::lock_guard lock(mutex_);
        kinds_.emplace(added->number, std::move(kind));
        return AssetType<T>(added);
    }

    // A reference to an asset, which begins to load in the background if it is new.
    template <class T>
    Asset<T> acquire(const AssetType<T>& type, const std::string& id) {
        return Asset<T>(this, entry(*type.kind_, id, [&] { return mas_acquire(registry_, type.number(), id.c_str()); }));
    }

    // The value of an asset by its number, null while there is none: for one that another host asked for.
    template <class T>
    std::shared_ptr<const T> value(const AssetType<T>& type, int64_t asset) {
        const detail::AssetEntryPtr e = entry(asset, type.number());
        return e && ready(*e) ? std::static_pointer_cast<const T>(e->current()) : nullptr;
    }

    // The same for another host's load that requires the asset, while it loads.
    template <class T>
    std::shared_ptr<const T> value(const AssetType<T>& type, const Required& required) {
        const detail::AssetEntryPtr e = entry(required.asset, type.number());
        return e ? std::static_pointer_cast<const T>(required.staged ? e->newest() : e->current()) : nullptr;
    }

    // Called for every asset of the type that was reloaded, when every asset of the round has its new value. old: the value
    // before, null when it had none.
    template <class T>
    void on_reload(const AssetType<T>& type, std::function<void(const std::string& id, const T* old, const T& now)> listener) {
        type.kind_->listeners.push_back([listener = std::move(listener)](const std::string& id, const std::shared_ptr<void>& old,
                                                                         const std::shared_ptr<void>& now) {
            listener(id, static_cast<const T*>(old.get()), *static_cast<const T*>(now.get()));
        });
    }

    // ---- the loop ------------------------------------------------------------------------------------------------------------

    // Runs finish steps, lands reloads and drops what nobody holds, until nothing is left or the budget is used up. Every frame,
    // from one thread. A reload lands completely even if that takes longer.
    void update(std::chrono::nanoseconds budget = std::chrono::nanoseconds::max()) {
        if (!loop_) throw Error("another host runs the loop of this asset registry");
        std::thread::id nobody{};
        const std::thread::id self = std::this_thread::get_id();
        if (!owner_.compare_exchange_strong(nobody, self) && nobody != self) {
            throw Error("the asset registry belongs to another thread");
        }
        if (updating_) throw Error("update called from inside an update");
        updating_ = true;
        const struct Done {
            bool& flag;
            ~Done() { flag = false; }
        } done{updating_};
        const auto start = std::chrono::steady_clock::now();
        for (bool more = false; more || std::chrono::steady_clock::now() - start < budget;) {
            mas_event event{};
            if (check(mas_next_event(registry_, &event)) == MAS_EVENT_NONE) {
                mas_job job{};
                if (!workerless_ || check(mas_job_next(registry_, 0, &job)) != 1) return;
                pass(job);
                continue;
            }
            more = event.more != 0;
            if (!handle(event) && others_.handle) others_.handle(event);
        }
    }

    // Runs a job of a type of this Assets, and answers whether it was one.
    bool run(const mas_job& job) {
        const detail::AssetEntryPtr e = entry(job.asset, job.type);
        if (!e) return false;
        load(*e);
        return true;
    }

    // Does what an event asks for, if it is about a type of this Assets. On the owner thread.
    bool handle(const mas_event& event) {
        if (event.kind == MAS_EVENT_DISPOSE) {  // the registry no longer knows it
            decltype(entries_)::node_type gone;  // dropped after the lock: a value may do anything as it goes
            const std::lock_guard lock(mutex_);
            if (!kinds_.contains(event.type)) return false;
            gone = entries_.extract(event.asset);
            return true;
        }
        const detail::AssetEntryPtr e = entry(event.asset, event.type);
        if (!e) return false;
        std::shared_ptr<void> dropped;  // destroyed at the end, outside the lock
        switch (event.kind) {
            case MAS_EVENT_READY: e->ready = true; break;
            case MAS_EVENT_FINISH: finish(*e); break;
            case MAS_EVENT_FAILED: {
                const bool none = mas_state(registry_, e->number) == MAS_STATE_FAILED;  // it had no value before either
                const std::lock_guard lock(e->mutex);
                dropped = std::exchange(none ? e->value : e->staged, nullptr);
                break;
            }
            case MAS_EVENT_COMMIT: {
                const std::lock_guard lock(e->mutex);
                if (e->staged) {
                    e->old = std::exchange(e->value, std::exchange(e->staged, nullptr));
                }
                e->ready = true;
                break;
            }
            case MAS_EVENT_RELOADED: {
                std::shared_ptr<void> old;
                std::shared_ptr<void> now;
                {
                    const std::lock_guard lock(e->mutex);
                    old = e->old;
                    now = e->value;
                }
                for (const auto& listener : e->kind->listeners) {
                    try {
                        listener(e->id, old, now);
                    } catch (const std::exception& x) {
                        warn_("a listener failed on the reload of " + e->label() + ": " + x.what());
                    }
                }
                break;
            }
            case MAS_EVENT_RETIRE: {
                const std::lock_guard lock(e->mutex);
                dropped = std::exchange(e->old, nullptr);
                break;
            }
            default: throw Error("unknown asset event " + std::to_string(event.kind));
        }
        return true;
    }

    // ---- changes --------------------------------------------------------------------------------------------------------------

    // Hot reload: assets made from a file in the folder that changed load again, and those that depend on them. prefix: what
    // comes before the file's path in the folder in the paths assets are read by.
    void watch(const std::filesystem::path& folder, const std::string& prefix, int32_t interval_ms = 250) {
        const std::u8string text = std::filesystem::absolute(folder).u8string();
        check(mas_watch(registry_, reinterpret_cast<const char*>(text.c_str()), prefix.c_str(), interval_ms));
    }

    // Reports a changed file (MAS_FILE_*); returns how many assets will reload.
    int32_t changed(const std::string& path, int32_t what = MAS_FILE_MODIFIED) {
        return static_cast<int32_t>(check(mas_changed(registry_, path.c_str(), what)));
    }

    mas_stats stats() const {
        mas_stats out{};
        check(mas_get_stats(registry_, &out));
        return out;
    }

private:
    template <class T>
    friend class Asset;
    friend class Load;
    using Entry = detail::AssetEntry;
    using EntryPtr = detail::AssetEntryPtr;

    static std::function<void(const std::string&)> with_default(std::function<void(const std::string&)> warn) {
        if (warn) return warn;
        return [](const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); };
    }

    static int64_t check(int64_t code) {
        if (code < 0) throw Error(mas_last_error());
        return code;
    }

    std::string text_of(int32_t (*call)(mas_registry*, int64_t, char*, int32_t), int64_t asset) const {
        std::string out(static_cast<size_t>(check(call(registry_, asset, nullptr, 0))), '\0');
        if (!out.empty()) check(call(registry_, asset, out.data(), static_cast<int32_t>(out.size() + 1)));
        return out;
    }

    // The entry of the asset the call returns; under one lock, so that no worker sees an asset without one.
    template <class Call>
    EntryPtr entry(detail::AssetKind& kind, const std::string& id, const Call& call) {
        const std::lock_guard lock(mutex_);
        return entry_locked(check(call()), kind, &id);
    }

    // The entry of an asset that may be new here: another host asked for it. Null when it is not of a type of this Assets.
    EntryPtr entry(int64_t asset, int32_t type) {
        const std::lock_guard lock(mutex_);
        const auto kind = kinds_.find(type);
        return kind == kinds_.end() ? nullptr : entry_locked(asset, *kind->second, nullptr);
    }

    EntryPtr entry_locked(int64_t number, detail::AssetKind& kind, const std::string* id) {
        const auto found = entries_.find(number);
        if (found != entries_.end()) return found->second;
        auto e = std::make_shared<Entry>();
        e->number = number;
        e->kind = &kind;
        e->id = id != nullptr ? *id : text_of(mas_id, number);
        entries_.emplace(number, e);
        return e;
    }

    bool ready(Entry& e) {
        if (e.ready) return true;
        if (check(mas_state(registry_, e.number)) != MAS_STATE_READY) return false;
        e.ready = true;
        return true;
    }

    std::shared_ptr<void> await(Entry& e) {
        while (!ready(e)) {
            if (detail::loading_asset != nullptr) {
                throw Error("while loading " + detail::loading_asset->label() + ", require " + e.label()
                            + " from the load instead of waiting for it: the two could wait for each other");
            }
            mas_job job{};
            if (check(mas_claim(registry_, e.number, &job)) == 1) {
                load(e);
                continue;
            }
            const int64_t state = check(mas_wait(registry_, e.number, -1));
            if (state == MAS_STATE_FAILED) throw Error(e.label() + " failed to load: " + text_of(mas_error, e.number));
            if (state == MAS_STATE_LOADED) await_owner(e);
        }
        return e.current();
    }

    // The asset waits for the owner thread: be it, or let it work.
    void await_owner(const Entry& e) {
        if (!loop_) {
            // Only the host that runs the loop knows which thread that is.
            if (others_.update) others_.update();
        } else {
            std::thread::id nobody{};
            const std::thread::id self = std::this_thread::get_id();
            if (owner_.compare_exchange_strong(nobody, self) || nobody == self) {
                if (updating_) throw Error(e.label() + " needs its finish step, which cannot run inside another one or a reload listener");
                update();
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // ---- loading ---------------------------------------------------------------------------------------------------------------

    void work() {
        mas_job job{};
        while (true) {
            const int32_t got = mas_job_next(registry_, -1, &job);
            if (got == MAS_ERR_CLOSED) return;
            if (got == 1) pass(job);
        }
    }

    void pass(const mas_job& job) {
        if (run(job)) return;
        if (others_.run) {
            others_.run(job);
        } else {
            mas_job_end(registry_, job.asset, "no host of the registry has this type of asset");
        }
    }

    void load(Entry& e) {
        const Entry* outer = std::exchange(detail::loading_asset, &e);
        std::string error;
        try {
            Load from(*this, e);
            std::shared_ptr<void> made = e.kind->load(from);
            if (!made) throw Error("its loader returned nothing");
            const std::lock_guard lock(e.mutex);
            // The first one counts from the end of the job on; a later one waits for its COMMIT.
            (e.value ? e.staged : e.value) = std::move(made);
        } catch (const std::exception& x) {
            error = *x.what() == '\0' ? "unknown error" : x.what();
        } catch (...) {
            error = "unknown error";
        }
        detail::loading_asset = outer;
        if (!error.empty()) warn_("asset " + e.label() + " did not load" + (e.current() ? "; the version before stays: " : ": ") + error);
        const int32_t ended = mas_job_end(registry_, e.number, error.empty() ? nullptr : error.c_str());
        if (ended != MAS_ERR_CLOSED) check(ended);  // closed while it loaded: nobody waits for it
    }

    void finish(Entry& e) {
        std::string error;
        try {
            e.kind->finish(e.id, e.newest().get());
        } catch (const std::exception& x) {
            error = *x.what() == '\0' ? "unknown error" : x.what();
            warn_("asset " + e.label() + " could not be finished: " + error);
        }
        check(mas_finish_end(registry_, e.number, error.empty() ? nullptr : error.c_str()));
    }

    // Waits for a dependency; the number says which. Returns MAS_USE_*.
    int64_t resolve(const Entry& e, int64_t dependency, const std::string& label) {
        while (true) {
            mas_job job{};
            const int64_t use = check(mas_job_resolve(registry_, e.number, dependency, &job));
            if (use == MAS_USE_CURRENT || use == MAS_USE_STAGED) return use;
            if (use == MAS_NO_VALUE) throw Error(label + " failed to load: " + text_of(mas_error, dependency));
            pass(job);
        }
    }

    AssetSource source_;
    std::function<void(const std::string&)> warn_;
    mas_registry* registry_;
    bool loop_;
    bool workerless_ = false;
    Others others_;

    std::mutex mutex_;  // for the two below
    std::map<int32_t, std::unique_ptr<detail::AssetKind>> kinds_;
    std::map<int64_t, EntryPtr> entries_;

    std::atomic<std::thread::id> owner_{};
    bool updating_ = false;  // the owner's
    std::vector<std::thread> workers_;
};

// ---- What needs all of Assets ------------------------------------------------------------------------------------------------------

template <class T>
std::shared_ptr<const T> Asset<T>::get() const {
    return std::static_pointer_cast<const T>(assets_->await(*entry_));
}

template <class T>
std::shared_ptr<const T> Asset<T>::get_if_ready() const {
    return assets_->ready(*entry_) ? std::static_pointer_cast<const T>(entry_->current()) : nullptr;
}

template <class T>
std::string Asset<T>::error() const {
    return assets_->text_of(mas_error, entry_->number);
}

template <class T>
void Asset<T>::reload() const {
    Assets::check(mas_reload(assets_->registry_, entry_->number));
}

template <class T>
void Asset<T>::release() {
    if (assets_ != nullptr) mas_release(assets_->registry_, entry_->number);
    assets_ = nullptr;
    entry_ = nullptr;
}

inline std::optional<std::string> Load::read_if_exists(const std::string& path) {
    Assets::check(mas_job_file(assets_.registry_, entry_.number, path.c_str()));
    return assets_.source_.read(path);
}

inline std::string Load::read(const std::string& path) {
    std::optional<std::string> bytes = read_if_exists(path);
    if (!bytes) throw Error("no file " + path);
    return *std::move(bytes);
}

inline std::vector<std::string> Load::list(const std::string& folder, const std::string& suffix) {
    Assets::check(mas_job_list(assets_.registry_, entry_.number, folder.c_str(), suffix.c_str()));
    return assets_.source_.list(folder, suffix);
}

template <class D>
std::shared_ptr<const D> Load::require(const AssetType<D>& type, const std::string& id) {
    const detail::AssetEntryPtr dependency =
        assets_.entry(*type.kind_, id, [&] { return mas_job_depend(assets_.registry_, entry_.number, type.number(), id.c_str()); });
    const int64_t use = assets_.resolve(entry_, dependency->number, dependency->label());
    return std::static_pointer_cast<const D>(use == MAS_USE_STAGED ? dependency->newest() : dependency->current());
}

template <class D>
void Load::prepare(const AssetType<D>& type, const std::string& id) {
    assets_.entry(*type.kind_, id, [&] { return mas_job_depend(assets_.registry_, entry_.number, type.number(), id.c_str()); });
}

inline Required Load::require(int32_t type, const std::string& id) {
    const int64_t dependency = Assets::check(mas_job_depend(assets_.registry_, entry_.number, type, id.c_str()));
    return {dependency, assets_.resolve(entry_, dependency, "'" + id + "'") == MAS_USE_STAGED};
}

}  // namespace mason::host
