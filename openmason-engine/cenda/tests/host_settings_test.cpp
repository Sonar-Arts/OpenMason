// The typed settings a C++ game uses (mason/host/settings.hpp, #224): every type through the store and its file, rules, listeners.
// The rules themselves are settings_test's. Plain CHECKs.

#include "mason/host/settings.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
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

using mason::host::Error;
using mason::host::Lists;
using mason::host::Setting;
using mason::host::Settings;

template <class Call>
std::string refused(const Call& call) {
    try {
        call();
    } catch (const Error& e) {
        return e.what();
    }
    return "";
}

struct Game {
    std::vector<std::string> warnings;
    Settings store{[this](const std::string& text) { warnings.push_back(text); }};
    Setting<bool>& music = store.add<bool>("music", true);
    Setting<int32_t>& fov = store.add<int32_t>("fov", 70, {.min = 30, .max = 110});
    Setting<float>& volume = store.add<float>("volume", 1.0f, {.min = 0, .max = 1});
    Setting<std::string>& tone = store.add<std::string>("tone", "aces", {.choices = {"aces", "agx"}, .flags = MST_IGNORE_CASE});
    Setting<std::optional<std::string>>& look = store.add<std::optional<std::string>>("look");
    Setting<Lists>& keys = store.add<Lists>("keys");
};

void test_values() {
    Game g;
    CHECK(g.music.get() && g.fov.get() == 70 && g.volume.get() == 1.0f && g.tone.get() == "aces" && !g.look.get() && g.keys.get().empty());

    std::vector<float> heard;
    g.volume.on_change([&](const float& v) { heard.push_back(v); });
    CHECK(g.volume.set(0.1f) && g.volume.get() == 0.1f);
    CHECK(!g.volume.set(0.1f));
    CHECK(g.volume.set(7.0f) && g.volume.get() == 1.0f);
    CHECK((heard == std::vector<float>{0.1f, 1.0f}));
    CHECK(g.warnings.empty());  // into its range is no news
    CHECK(!g.volume.set(std::numeric_limits<float>::quiet_NaN()) && g.volume.get() == 1.0f && g.warnings.size() == 1);

    CHECK(g.tone.set("AGX") && g.tone.get() == "agx" && g.warnings.size() == 1);
    CHECK(g.tone.set("none") && g.tone.get() == "aces" && g.warnings.size() == 2);
    CHECK(g.warnings.back() == "setting 'tone' has no choice 'none'; using 'aces'");

    CHECK(g.look.set("hat") && g.look.get() == "hat" && g.look.reset() && !g.look.get() && !g.look.reset());
    CHECK(g.fov.problem(20) == "must be between 30 and 110" && !g.fov.problem(30));

    const Lists lists{{"jump", {"space", "a \"b\"\\\n\x01"}}, {"none", {}}, {"\xC3\xA4", {"\xF0\x9F\x94\xA5"}}};
    CHECK(g.keys.set(lists) && g.keys.get() == lists);
}

void test_file() {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / u8"mason_h\u00F6st_settings.json";
    std::filesystem::remove(file);
    {
        Game g;
        CHECK(!g.store.load(file));
        g.fov.set(90);
        g.keys.set({{"jump", {"space"}}});
        g.store.save(file);
    }
    {
        Game g;
        int calls = 0;
        g.fov.on_change([&](const int32_t& v) {
            calls++;
            CHECK(calls > 1 || (v == 90 && g.keys.get().size() == 1));  // the whole file is in place
        });
        g.music.on_change([&](const bool&) { calls += 100; });
        CHECK(g.store.load(file) && calls == 1 && g.warnings.empty());
        std::ifstream in(file, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        in.close();
        CHECK(text == g.store.to_json());
        g.store.load_json(R"({"fov": 500, "music": 3, "keys": {"\u0061\ud83d\udd25": ["x"]}})");
        CHECK(g.fov.get() == 110 && g.music.get() && g.warnings.size() == 2);
        CHECK((g.keys.get() == Lists{{"a\xF0\x9F\x94\xA5", {"x"}}}));
        CHECK(refused([&] { g.store.load_json("[]"); }).starts_with("settings: "));
    }
    std::filesystem::remove(file);
}

void test_declarations() {
    Game g;
    CHECK(!refused([&] { g.store.add<bool>("fov"); }).empty());
    CHECK(!refused([&] { g.store.add<std::string>("mode", "c", {.choices = {"a", "b"}}); }).empty());
}

}  // namespace

int main() {
    test_values();
    test_file();
    test_declarations();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("host_settings ok");
    return 0;
}
