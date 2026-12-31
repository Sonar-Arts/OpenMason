// The Mason asset registry (mas_*, OpenMason #133): a small host whose assets are lines of text, read
// from a map of "files". Loading on one thread and on many, references, dependencies, the finish
// step, reload rounds and their failures, and the watcher on a real folder. Plain CHECKs.

#include "mason/assets.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

// A file is "text" or "text > dep,dep": the value of its asset is the text followed by the values of
// its dependencies in brackets. A text starting with '!' does not load; one starting with '?' fails
// its finish step.
struct Host {
    mas_registry* registry = mas_create();
    int32_t plain = mas_type_add(registry, "plain", 0);
    int32_t uploaded = mas_type_add(registry, "uploaded", MAS_TYPE_FINISH);

    std::mutex mutex;
    std::map<std::string, std::string> files;
    std::map<int64_t, std::string> staged;
    std::map<int64_t, std::string> current;
    std::map<int64_t, std::string> retired;
    std::map<int64_t, std::string> finished;
    std::map<int64_t, std::string> names;
    std::vector<std::string> log;  // events, "kind name"
    std::map<std::string, int> loads;
    bool landing = false;

    ~Host() { mas_destroy(registry); }

    int64_t acquire(const std::string& id, bool finish = false) {
        const std::lock_guard lock(mutex);
        const int64_t a = mas_acquire(registry, finish ? uploaded : plain, id.c_str());
        if (a > 0) names[a] = id;
        return a;
    }

    std::string read(const std::string& path) {
        const std::lock_guard lock(mutex);
        const auto it = files.find(path);
        return it == files.end() ? "!missing" : it->second;
    }

    void run(const mas_job& job) {
        std::string id;
        {
            const std::lock_guard lock(mutex);
            id = names[job.asset];
            loads[id]++;
        }
        CHECK(mas_job_file(registry, job.asset, id.c_str()) == MAS_OK);
        std::string text = read(id);
        std::string deps;
        if (const size_t at = text.find(" > "); at != std::string::npos) {
            deps = text.substr(at + 3);
            text.resize(at);
        }
        std::string value = text;
        while (!deps.empty()) {
            const size_t comma = deps.find(',');
            std::string dep = deps.substr(0, comma);
            deps = comma == std::string::npos ? "" : deps.substr(comma + 1);
            const bool finish = dep[0] == '*';
            if (finish) dep.erase(0, 1);
            int64_t number;
            {
                const std::lock_guard lock(mutex);
                number = mas_job_depend(registry, job.asset, finish ? uploaded : plain, dep.c_str());
                if (number > 0) names[number] = dep;
            }
            if (number < 0) {
                CHECK(mas_job_end(registry, job.asset, mas_last_error()) == MAS_OK);
                return;
            }
            mas_job nested{};
            int32_t answer;
            while ((answer = mas_job_resolve(registry, job.asset, number, &nested)) == MAS_RUN_JOB) run(nested);
            const std::lock_guard lock(mutex);
            if (answer == MAS_USE_CURRENT) value += "[" + current[number] + "]";
            else if (answer == MAS_USE_STAGED) value += "[" + newest(number) + "]";
            else if (answer == MAS_NO_VALUE) value += "[none]";
            else CHECK(false);
        }
        if (text[0] == '!') {
            CHECK(mas_job_end(registry, job.asset, text.c_str()) == MAS_OK);
            return;
        }
        {
            const std::lock_guard lock(mutex);
            // The first value is in place before the job ends; a newer one waits for its COMMIT.
            (current.contains(job.asset) ? staged : current)[job.asset] = value;
        }
        CHECK(mas_job_end(registry, job.asset, nullptr) == MAS_OK);
    }

    std::string& newest(int64_t asset) { return staged.contains(asset) ? staged[asset] : current[asset]; }

    void drop_newest(int64_t asset) {
        if (staged.erase(asset) == 0) current.erase(asset);
    }

    bool run_one() {
        mas_job job{};
        if (mas_job_next(registry, 0, &job) != 1) return false;
        run(job);
        return true;
    }

    // One event; false when there is none.
    bool event() {
        mas_event e{};
        const int32_t kind = mas_next_event(registry, &e);
        CHECK(kind >= 0);
        CHECK(kind == e.kind);
        if (kind == MAS_EVENT_NONE) {
            CHECK(!landing);
            return false;
        }
        landing = e.more != 0;
        std::unique_lock lock(mutex);
        const std::string name = names[e.asset];
        switch (kind) {
            case MAS_EVENT_READY:
                log.push_back("ready " + name);
                CHECK(e.revision == 1);
                CHECK(current.contains(e.asset));
                break;
            case MAS_EVENT_FAILED:
                log.push_back("failed " + name);
                if (mas_state(registry, e.asset) == MAS_STATE_READY) staged.erase(e.asset);
                else drop_newest(e.asset);
                break;
            case MAS_EVENT_FINISH: {
                log.push_back("finish " + name);
                std::string& value = newest(e.asset);
                const bool ok = value[0] != '?';
                if (ok) finished[e.asset] = value;  // what a GL upload would hold
                lock.unlock();
                CHECK(mas_finish_end(registry, e.asset, ok ? nullptr : "upload refused") == MAS_OK);
                break;
            }
            case MAS_EVENT_COMMIT:
                log.push_back("commit " + name);
                if (staged.contains(e.asset)) {
                    retired[e.asset] = current[e.asset];
                    current[e.asset] = staged[e.asset];
                    staged.erase(e.asset);
                }
                CHECK((e.revision > 1) == retired.contains(e.asset));
                break;
            case MAS_EVENT_RELOADED: log.push_back("reloaded " + name); break;
            case MAS_EVENT_RETIRE:
                log.push_back("retire " + name);
                CHECK(retired.contains(e.asset));
                retired.erase(e.asset);
                break;
            case MAS_EVENT_DISPOSE:
                log.push_back("dispose " + name);
                current.erase(e.asset);
                break;
            default: CHECK(false);
        }
        return true;
    }

    // Loads and events until nothing is left to do.
    void drain() {
        while (event() || run_one()) {
        }
        CHECK(retired.empty());
        CHECK(staged.empty());
    }

    void write(const std::string& path, const std::string& text) {
        bool existed;
        {
            const std::lock_guard lock(mutex);
            existed = files.contains(path);
            files[path] = text;
        }
        mas_changed(registry, path.c_str(), existed ? MAS_FILE_MODIFIED : MAS_FILE_CREATED);
    }

    std::string value(int64_t asset) {
        const std::lock_guard lock(mutex);
        return current.contains(asset) ? current[asset] : "";
    }

    std::vector<std::string> take_log() { return std::exchange(log, {}); }

    std::string error(int64_t asset) {
        char text[256];
        CHECK(mas_error(registry, asset, text, sizeof text) >= 0);
        return text;
    }
};

using Log = std::vector<std::string>;

bool error_mentions(const char* text) { return std::strstr(mas_last_error(), text) != nullptr; }

void test_arguments() {
    CHECK(mas_abi_version() == MAS_ABI_VERSION);
    Host h;
    CHECK(h.plain == 0 && h.uploaded == 1);
    CHECK(mas_type_add(h.registry, "plain", 0) == MAS_ERR_ARG && error_mentions("exists"));
    CHECK(mas_type_add(h.registry, "", 0) == MAS_ERR_ARG);
    CHECK(mas_type_add(h.registry, "odd", 8) == MAS_ERR_ARG);
    CHECK(mas_type_add(nullptr, "x", 0) == MAS_ERR_ARG);
    CHECK(mas_acquire(h.registry, 7, "a") == MAS_ERR_ARG);
    CHECK(mas_acquire(h.registry, 0, "") == MAS_ERR_ARG);
    CHECK(mas_state(h.registry, 99) == MAS_ERR_ARG && error_mentions("99"));
    CHECK(mas_release(h.registry, 99) == MAS_ERR_ARG);
    CHECK(mas_job_end(h.registry, 99, nullptr) == MAS_ERR_ARG);
    CHECK(mas_find(h.registry, 0, "a") == 0);
    char id[4] = "xyz";
    CHECK(mas_id(h.registry, 99, id, 4) == MAS_ERR_ARG);
    const int64_t named = mas_acquire(h.registry, 0, "/a.txt");
    CHECK(mas_id(h.registry, named, nullptr, 0) == 6 && mas_id(h.registry, named, id, 4) == 6 && std::strcmp(id, "/a.") == 0);
    CHECK(mas_release(h.registry, named) == MAS_OK);
    CHECK(mas_changed(h.registry, "a", 9) == MAS_ERR_ARG);
    CHECK(mas_watch(h.registry, "/no/such/folder", "/", 50) == MAS_ERR_IO);
    CHECK(mas_watch(h.registry, ".", "/", 1) == MAS_ERR_ARG);
    mas_destroy(nullptr);
    mas_shutdown(nullptr);
}

void test_loading_and_references() {
    Host h;
    h.files["a"] = "A";
    const int64_t a = h.acquire("a");
    CHECK(a > 0);
    CHECK(h.acquire("a") == a);  // shared
    CHECK(mas_find(h.registry, h.plain, "a") == a);
    CHECK(mas_find(h.registry, h.uploaded, "a") == 0);
    CHECK(mas_refs(h.registry, a) == 2);
    CHECK(mas_state(h.registry, a) == MAS_STATE_QUEUED);
    CHECK(mas_wait(h.registry, a, 1) == MAS_STATE_QUEUED);  // nobody loads it

    mas_job job{};
    CHECK(mas_claim(h.registry, a, &job) == 1 && job.asset == a && job.reload == 0);
    CHECK(mas_claim(h.registry, a, &job) == 0);
    CHECK(mas_state(h.registry, a) == MAS_STATE_LOADING);
    h.run(job);
    CHECK(mas_state(h.registry, a) == MAS_STATE_READY);  // no finish step: any thread completes it
    CHECK(mas_job_end(h.registry, a, nullptr) == MAS_ERR_STATE);
    CHECK(mas_job_file(h.registry, a, "x") == MAS_ERR_STATE);
    h.drain();
    CHECK(h.value(a) == "A");
    CHECK(h.take_log() == Log{"ready a"});

    CHECK(mas_release(h.registry, a) == MAS_OK);
    h.drain();
    CHECK(h.take_log().empty());
    CHECK(mas_release(h.registry, a) == MAS_OK);
    CHECK(mas_release(h.registry, a) == MAS_ERR_STATE);
    CHECK(h.acquire("a") == a);  // held again before the owner thread looked: kept
    h.drain();
    CHECK(h.take_log().empty());
    CHECK(mas_release(h.registry, a) == MAS_OK);
    h.drain();
    CHECK(h.take_log() == Log{"dispose a"});
    CHECK(mas_state(h.registry, a) == MAS_ERR_ARG);
    const int64_t again = h.acquire("a");
    CHECK(again > a);  // numbers are not used twice
    CHECK(mas_release(h.registry, again) == MAS_OK);  // released before it was loaded
    h.drain();
    CHECK(h.take_log() == Log{"dispose a"});
    CHECK(h.loads["a"] == 1);
}

void test_released_while_loading() {
    Host h;
    h.files["a"] = "A";
    const int64_t a = h.acquire("a");
    mas_job job{};
    CHECK(mas_job_next(h.registry, 0, &job) == 1);
    CHECK(mas_release(h.registry, a) == MAS_OK);
    CHECK(!h.event());  // not while a thread works on it
    h.run(job);
    h.drain();
    CHECK((h.take_log() == Log{"ready a", "dispose a"}));
}

void test_dependencies() {
    Host h;
    h.files = {{"top", "T > left,right"}, {"left", "L > base"}, {"right", "R > base"}, {"base", "B"}};
    const int64_t top = h.acquire("top");
    CHECK(h.run_one());  // no workers: the loading thread runs what it needs
    h.drain();
    CHECK(h.value(top) == "T[L[B]][R[B]]");
    CHECK(h.loads["base"] == 1);
    const int64_t base = mas_find(h.registry, h.plain, "base");
    CHECK(mas_refs(h.registry, base) == 2);
    CHECK(mas_release(h.registry, base) == MAS_ERR_STATE);  // the dependents' references
    h.take_log();
    CHECK(mas_release(h.registry, top) == MAS_OK);
    h.drain();
    mas_stats stats{};
    CHECK(mas_get_stats(h.registry, &stats) == MAS_OK && stats.assets == 0);
    CHECK(h.take_log().size() == 4 && h.current.empty());
}

void test_cycles() {
    Host h;
    h.files = {{"a", "A > b"}, {"b", "B > c"}, {"c", "C > a"}, {"self", "S > self"}};
    const int64_t a = h.acquire("a");
    const int64_t self = h.acquire("self");
    h.drain();
    CHECK(h.value(a) == "A[B[none]]");  // c could not load, and says why
    const int64_t c = mas_find(h.registry, h.plain, "c");
    CHECK(mas_state(h.registry, c) == MAS_STATE_FAILED);
    CHECK(h.error(c).find("depend on each other") != std::string::npos);
    CHECK(mas_state(h.registry, self) == MAS_STATE_FAILED);
    h.write("c", "C");  // mended
    h.drain();
    CHECK(h.value(a) == "A[B[C]]");
    // Turning a dependency around is no cycle: both are read anew.
    CHECK(h.acquire("c") == c);
    h.write("a", "A");
    h.write("c", "C > a");
    h.drain();
    CHECK(h.value(c) == "C[A]" && h.value(a) == "A");
}

void test_finish_step() {
    Host h;
    h.files = {{"model", "M > *skin"}, {"skin", "S"}, {"bad", "?B"}, {"user", "U > *bad"}};
    const int64_t model = h.acquire("model", true);
    while (h.run_one()) {
    }
    CHECK(mas_state(h.registry, model) == MAS_STATE_LOADED);
    CHECK(mas_wait(h.registry, model, -1) == MAS_STATE_LOADED);  // only the owner thread can go on
    h.drain();
    CHECK(mas_state(h.registry, model) == MAS_STATE_READY);
    CHECK((h.take_log() == Log{"finish skin", "ready skin", "finish model", "ready model"}));
    CHECK(mas_finish_end(h.registry, model, nullptr) == MAS_ERR_STATE);

    const int64_t user = h.acquire("user");
    h.drain();
    const int64_t bad = mas_find(h.registry, h.uploaded, "bad");
    CHECK(mas_state(h.registry, bad) == MAS_STATE_FAILED && h.error(bad) == "upload refused");
    CHECK(mas_state(h.registry, user) == MAS_STATE_READY);  // its loader took what there was
}

void test_reload_round() {
    Host h;
    h.files = {{"top", "T > *mid,other"}, {"mid", "M > base"}, {"base", "B"}, {"other", "O"}};
    const int64_t top = h.acquire("top");
    h.drain();
    CHECK(h.value(top) == "T[M[B]][O]");
    h.take_log();

    CHECK(mas_changed(h.registry, "unknown", MAS_FILE_MODIFIED) == 0);
    h.write("base", "B2");
    h.drain();
    CHECK(h.value(top) == "T[M[B2]][O]");
    CHECK(h.loads["other"] == 1);
    CHECK((h.take_log() == Log{"finish mid", "commit base", "commit mid", "commit top", "reloaded base", "reloaded mid",
                               "reloaded top", "retire base", "retire mid", "retire top"}));
    mas_stats stats{};
    CHECK(mas_get_stats(h.registry, &stats) == MAS_OK);
    CHECK(stats.reloads == 1 && stats.reloaded == 3 && stats.ready == 4 && stats.loading == 0);

    // The old values stay until all new ones land.
    h.write("base", "B3");
    CHECK(!h.event());  // the round starts
    CHECK(h.run_one());
    CHECK(h.value(top) == "T[M[B2]][O]");
    CHECK(mas_state(h.registry, top) == MAS_STATE_READY);
    h.drain();
    CHECK(h.value(top) == "T[M[B3]][O]");

    // A dependency given up is let go of.
    h.write("top", "T > *mid");
    h.drain();
    CHECK(mas_find(h.registry, h.plain, "other") == 0);
    // And one taken up is loaded.
    h.files["new"] = "N";
    h.write("top", "T > new");
    h.drain();
    CHECK(h.value(top) == "T[N]");
    CHECK(mas_find(h.registry, h.uploaded, "mid") == 0 && mas_find(h.registry, h.plain, "base") == 0);

    CHECK(mas_reload(h.registry, top) == MAS_OK);
    h.take_log();
    h.drain();
    CHECK((h.take_log() == Log{"commit top", "reloaded top", "retire top"}));
}

void test_reload_failures() {
    Host h;
    h.files = {{"top", "T > base"}, {"base", "B"}, {"gpu", "G"}, {"scene", "S > *gpu"}, {"level", "L > scene"}};
    const int64_t top = h.acquire("top");
    const int64_t level = h.acquire("level");
    h.drain();
    h.take_log();
    h.write("base", "!broken");
    h.drain();
    const int64_t base = mas_find(h.registry, h.plain, "base");
    CHECK(h.value(base) == "B" && h.value(top) == "T[B]");  // the last good one stays
    CHECK(mas_state(h.registry, base) == MAS_STATE_READY && h.error(base) == "!broken");
    CHECK((h.take_log() == Log{"failed base", "commit top", "reloaded top", "retire top"}));
    h.write("base", "B2");
    h.drain();
    CHECK(h.value(top) == "T[B2]" && h.error(base).empty());
    h.take_log();

    // A finish step that fails takes back what was loaded against the new value.
    h.write("gpu", "?G2");
    h.drain();
    CHECK(h.value(level) == "L[S[G]]");
    CHECK((h.take_log() == Log{"finish gpu", "failed gpu", "failed scene", "failed level"}));
    h.write("gpu", "G3");
    h.drain();
    CHECK(h.value(level) == "L[S[G3]]");
    const int64_t gpu = mas_find(h.registry, h.uploaded, "gpu");
    CHECK(h.finished[gpu] == "G3" && h.value(gpu) == "G3");

    // An asset that never loaded appears when its file does.
    const int64_t late = h.acquire("late");
    h.drain();
    CHECK(mas_state(h.registry, late) == MAS_STATE_FAILED);
    h.take_log();
    h.write("late", "here");
    h.drain();
    CHECK(h.value(late) == "here");
    CHECK((h.take_log() == Log{"commit late", "reloaded late"}));  // no old value to retire
}

void test_changes_during_loads() {
    Host h;
    h.files = {{"a", "A1"}, {"b", "B > a"}};
    const int64_t a = h.acquire("a");
    mas_job job{};
    CHECK(mas_job_next(h.registry, 0, &job) == 1);
    CHECK(mas_job_file(h.registry, a, "a") == MAS_OK);
    h.write("a", "A2");  // after the load named it: whatever it read may be old
    h.run(job);
    h.drain();
    CHECK(h.value(a) == "A2" && h.loads["a"] == 2);

    // A change while a round runs makes the next one.
    h.write("a", "A3");
    CHECK(!h.event());
    CHECK(mas_job_next(h.registry, 0, &job) == 1 && job.reload == 1);
    CHECK(mas_job_file(h.registry, a, "a") == MAS_OK);
    // Something that starts to use it now does so with the value there is ...
    const int64_t b = h.acquire("b");
    mas_job first{};
    CHECK(mas_claim(h.registry, b, &first) == 1);
    h.run(first);
    CHECK(mas_state(h.registry, b) == MAS_STATE_READY);
    CHECK(h.event());
    CHECK(h.value(b) == "B[A2]");
    h.write("a", "A4");
    h.run(job);
    h.drain();
    // ... and follows once the round has landed.
    CHECK(h.value(a) == "A4" && h.value(b) == "B[A4]");
}

void test_listings() {
    Host h;
    const int64_t a = mas_acquire(h.registry, h.plain, "catalog");
    h.names[a] = "catalog";
    h.files["catalog"] = "C";
    mas_job job{};
    CHECK(mas_job_next(h.registry, 0, &job) == 1);
    CHECK(mas_job_list(h.registry, a, "/sbe/Mobs/", ".sbe") == MAS_OK);
    h.current[a] = "C";
    CHECK(mas_job_end(h.registry, a, nullptr) == MAS_OK);
    h.event();
    CHECK(mas_changed(h.registry, "/sbe/Mobs/Cow.sbe", MAS_FILE_MODIFIED) == 0);
    CHECK(mas_changed(h.registry, "/sbe/Mobs/Cow.txt", MAS_FILE_CREATED) == 0);
    CHECK(mas_changed(h.registry, "/sbe/Mobs/Old/Cow.sbe", MAS_FILE_CREATED) == 0);
    CHECK(mas_changed(h.registry, "/sbe/Mobs/Cow.sbe", MAS_FILE_CREATED) == 1);
    CHECK(mas_changed(h.registry, "/sbe/Mobs/Cow.sbe", MAS_FILE_DELETED) == 1);
    h.drain();
}

// Many workers, an owner thread that pumps, files that keep changing, assets that come and go.
void test_threads() {
    Host h;
    constexpr int kAssets = 60;
    const auto name = [](int i) { return "n" + std::to_string(i); };
    const auto text = [&](int i, int version) {
        std::string t = "v" + std::to_string(version);
        std::string deps;
        for (int d = i * 2 + 1; d <= i * 2 + 3 && d < kAssets; d++) {
            deps += (deps.empty() ? "" : ",") + std::string(d % 5 == 0 ? "*" : "") + name(d);
        }
        return deps.empty() ? t : t + " > " + deps;
    };
    for (int i = 0; i < kAssets; i++) h.files[name(i)] = text(i, 0);
    std::vector<std::thread> workers;
    for (int i = 0; i < 6; i++) {
        workers.emplace_back([&h] {
            mas_job job{};
            for (;;) {
                const int32_t got = mas_job_next(h.registry, -1, &job);
                if (got == MAS_ERR_CLOSED) return;
                CHECK(got == 1);
                h.run(job);
            }
        });
    }
    std::atomic<bool> writing{true};
    std::thread writer([&] {
        for (int v = 1; v <= 200; v++) {
            h.write(name((v * 37) % kAssets), text((v * 37) % kAssets, v));
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        writing = false;
    });
    const int64_t root = h.acquire(name(0));
    int turn = 0;
    while (writing || turn < 50) {
        const int64_t extra = h.acquire(name(1 + turn % 4), (1 + turn % 4) % 5 == 0);
        while (h.event()) {
        }
        CHECK(mas_release(h.registry, extra) == MAS_OK);
        turn++;
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    writer.join();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    int quiet = 0;
    while (quiet < 20 && std::chrono::steady_clock::now() < deadline) {
        const bool any = h.event();
        mas_stats stats{};
        mas_get_stats(h.registry, &stats);
        quiet = any || stats.loading > 0 ? 0 : quiet + 1;
        if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(quiet == 20);
    mas_shutdown(h.registry);
    for (std::thread& w : workers) w.join();

    // Every value is what its files say, all the way down.
    std::map<std::string, std::string> expected;
    for (int i = kAssets - 1; i >= 0; i--) {
        std::string t = h.files[name(i)];
        t.resize(std::min(t.find(" > "), t.size()));
        for (int d = i * 2 + 1; d <= i * 2 + 3 && d < kAssets; d++) {
            t += "[" + expected[name(d)] + "]";
        }
        expected[name(i)] = t;
    }
    CHECK(h.value(root) == expected[name(0)]);
    CHECK(h.retired.empty() && h.staged.empty());
    for (int i = 5; i < kAssets; i += 5) {
        const int64_t a = mas_find(h.registry, h.uploaded, name(i).c_str());
        CHECK(a > 0 && h.finished[a] == expected[name(i)]);
    }
    CHECK(mas_acquire(h.registry, h.plain, "x") == MAS_ERR_CLOSED);
}

void test_shutdown_wakes_waiters() {
    Host h;
    const int64_t a = h.acquire("a");
    mas_job job{};
    CHECK(mas_job_next(h.registry, 0, &job) == 1);
    std::atomic<int> closed{0};
    std::thread worker([&] {
        mas_job none{};
        if (mas_job_next(h.registry, -1, &none) == MAS_ERR_CLOSED) closed++;
    });
    std::thread waiter([&] {
        if (mas_wait(h.registry, a, -1) == MAS_ERR_CLOSED) closed++;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    mas_shutdown(h.registry);
    worker.join();
    waiter.join();
    CHECK(closed == 2);
    CHECK(mas_job_end(h.registry, a, "gone") == MAS_OK);  // a running job may still end
}

void test_watcher() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("mas_watch_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir / "sub");
    fs::create_directories(dir / ".git");
    const auto put = [&](const fs::path& p, const std::string& text) { std::ofstream(dir / p, std::ios::binary) << text; };
    put("sub/a.txt", "one");
    put(".git/x.txt", "one");
    {
        Host h;
        h.files = {{"/res/sub/a.txt", "A"}, {"/res/sub/b.txt", "B"}, {"/res/.git/x.txt", "X"}};
        h.acquire("/res/sub/a.txt");
        h.acquire("/res/sub/b.txt");
        h.acquire("/res/.git/x.txt");
        h.drain();
        const auto wait_for = [&](const std::string& path, int loads) {
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (h.loads[path] < loads && std::chrono::steady_clock::now() < until) {
                h.drain();
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return h.loads[path];
        };
        CHECK(mas_watch(h.registry, reinterpret_cast<const char*>(dir.u8string().c_str()), "/res/", 20) == MAS_OK);
        mas_stats stats{};
        CHECK(mas_get_stats(h.registry, &stats) == MAS_OK && stats.watched == 1);
        put(".git/x.txt", "changed");
        put("sub/a.txt", "changed");
        CHECK(wait_for("/res/sub/a.txt", 2) == 2);
        put("sub/b.txt", "new");
        CHECK(wait_for("/res/sub/b.txt", 2) == 2);
        fs::remove(dir / "sub/a.txt");
        CHECK(wait_for("/res/sub/a.txt", 3) == 3);
        CHECK(h.loads["/res/sub/b.txt"] == 2);
        CHECK(h.loads["/res/.git/x.txt"] == 1);
    }
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

}  // namespace

int main() {
    test_arguments();
    test_loading_and_references();
    test_released_while_loading();
    test_dependencies();
    test_cycles();
    test_finish_step();
    test_reload_round();
    test_reload_failures();
    test_changes_during_loads();
    test_listings();
    test_threads();
    test_shutdown_wakes_waiters();
    test_watcher();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("asset_registry ok");
    return 0;
}
