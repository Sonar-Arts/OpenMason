// The settings store (mst_*, OpenMason #138): rules, changes, the file.

#include "mason/settings.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

struct Store {
    mst_store* s = mst_create();
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { mst_destroy(s); }

    int32_t number(const char* name, int32_t type, double value, double min = -kInf, double max = kInf, double step = 0,
                   int32_t flags = 0) {
        mst_setting d{};
        d.name = name;
        d.type = type;
        d.flags = flags;
        d.min = min;
        d.max = max;
        d.step = step;
        d.number = value;
        return mst_add(s, &d);
    }

    int32_t text(const char* name, const char* value, int32_t flags = 0, std::vector<const char*> choices = {},
                 int32_t type = MST_TEXT) {
        mst_setting d{};
        d.name = name;
        d.type = type;
        d.flags = flags;
        d.text = value;
        d.choices = choices.data();
        d.choice_count = static_cast<int32_t>(choices.size());
        return mst_add(s, &d);
    }

    int32_t read(const std::string& json) { return mst_read(s, json.data(), static_cast<int64_t>(json.size())); }
    std::string str(int32_t i) const { return mst_text(s, i); }
    std::string problems() const { return mst_problems(s); }

    // The file's text with LF line ends, whatever the platform writes.
    std::string written() {
        std::string out;
        for (const char* c = mst_write(s); *c != '\0'; ++c) {
            if (*c != '\r') out += *c;
        }
        return out;
    }
};

std::string error() { return mst_last_error(); }

void test_declarations() {
    CHECK(mst_abi_version() == MST_ABI_VERSION);
    Store t;
    CHECK(t.number("sound", MST_BOOL, 1) == 0);
    CHECK(t.number("fps", MST_INT, 500, 30, 260) == 1);
    CHECK(mst_number(t.s, 1) == 260);  // a default is brought into the range
    CHECK(t.number("sound", MST_INT, 1) == MST_ERR_ARG && error() == "sound is already a setting");
    CHECK(t.number("", MST_INT, 1) == MST_ERR_ARG && t.number("x", 9, 1) == MST_ERR_ARG);
    CHECK(t.number("x", MST_INT, 1, 5, 4) == MST_ERR_ARG && t.number("x", MST_FLOAT, kNan) == MST_ERR_ARG);
    CHECK(t.number("x", MST_INT, 1, 0, 4, -1) == MST_ERR_ARG);
    CHECK(t.text("x", "z", 0, {"a", "b"}) == MST_ERR_ARG && error() == "x: the default must be one of a, b");
    CHECK(t.text("x", "", MST_REQUIRED | MST_OPTIONAL) == MST_ERR_ARG);
    CHECK(t.text("x", "[1]", 0, {}, MST_LISTS) == MST_ERR_ARG);
    CHECK(mst_add(nullptr, nullptr) == MST_ERR_ARG && mst_add(t.s, nullptr) == MST_ERR_ARG);
    CHECK(t.text("name", nullptr) == 2 && t.str(2).empty());  // refused declarations took no number
    CHECK(mst_text(t.s, 0) == nullptr && mst_text(t.s, 9) == nullptr && mst_text(t.s, -1) == nullptr);
    CHECK(mst_number(t.s, 2) == 0 && mst_number(t.s, 9) == 0);
    mst_destroy(nullptr);
}

void test_numbers() {
    Store t;
    const int32_t on = t.number("on", MST_BOOL, 0);
    const int32_t fps = t.number("fps", MST_INT, 240, 30, 260);
    const int32_t reach = t.number("reach", MST_INT, 128, 64, 384, 32);
    const int32_t opacity = t.number("opacity", MST_FLOAT, 1, 0.1, 1);
    const int32_t port = t.number("port", MST_INT, 25565);
    const int32_t zoom = t.number("zoom", MST_FLOAT, 1, 0, 1, 0.3);
    CHECK(mst_set_number(t.s, on, 1) == MST_CHANGED && mst_set_number(t.s, on, 1) == 0);
    CHECK(mst_set_number(t.s, fps, 9999) == (MST_CHANGED | MST_ADJUSTED) && mst_number(t.s, fps) == 260);
    CHECK(mst_set_number(t.s, fps, 9999) == MST_ADJUSTED);
    CHECK(mst_set_number(t.s, fps, 60) == MST_CHANGED);
    CHECK(mst_set_number(t.s, fps, 60.5) == MST_ERR_VALUE && mst_number(t.s, fps) == 60);
    // The step rounds to the nearest, halves up, and never leaves the range.
    const double steps[][2] = {{0, 64}, {79, 64}, {80, 96}, {140, 128}, {150, 160}, {383, 384}, {10000, 384}};
    for (const auto& c : steps) {
        mst_set_number(t.s, reach, c[0]);
        CHECK(mst_number(t.s, reach) == c[1]);
    }
    CHECK(mst_set_number(t.s, zoom, 1) >= 0 && mst_number(t.s, zoom) == static_cast<double>(0.9F));
    // A float is held as one.
    CHECK(mst_set_number(t.s, opacity, 0.7) == MST_CHANGED && mst_number(t.s, opacity) == static_cast<double>(0.7F));
    CHECK(mst_set_number(t.s, opacity, 0) == (MST_CHANGED | MST_ADJUSTED));
    CHECK(mst_number(t.s, opacity) == static_cast<double>(0.1F));
    CHECK(mst_set_number(t.s, opacity, kNan) == MST_ERR_VALUE && mst_set_number(t.s, opacity, kInf) == MST_ERR_VALUE);
    CHECK(mst_number(t.s, opacity) == static_cast<double>(0.1F));
    CHECK(mst_set_number(t.s, port, 3e9) == MST_ERR_VALUE && mst_number(t.s, port) == 25565);
    CHECK(mst_set_text(t.s, fps, "60") == MST_ERR_ARG && mst_set_number(t.s, 99, 1) == MST_ERR_ARG);
    CHECK(mst_reset(t.s, fps) == MST_CHANGED && mst_number(t.s, fps) == 240 && mst_reset(t.s, fps) == 0);

    CHECK(mst_check_number(t.s, fps, 30) == MST_OK && mst_check_number(t.s, reach, 150) == MST_OK);
    CHECK(mst_check_number(t.s, fps, 1) == MST_ERR_VALUE && error() == "must be between 30 and 260");
    CHECK(mst_check_number(t.s, opacity, 0.1) == MST_OK);
    CHECK(mst_check_number(t.s, opacity, 0.05) == MST_ERR_VALUE && error() == "must be between 0.1 and 1");
    CHECK(mst_check_number(t.s, opacity, kNan) == MST_ERR_VALUE);
    const int32_t dim = t.number("dim", MST_FLOAT, 0.5, 0.1, 0.6);  // the nearest floats lie above both ends
    CHECK(mst_check_number(t.s, dim, 0.1) == MST_OK && mst_check_number(t.s, dim, static_cast<double>(0.6F)) == MST_OK);
    CHECK(mst_check_number(t.s, dim, 0.61) == MST_ERR_VALUE);
    CHECK(mst_check_number(t.s, port, 3e9) == MST_ERR_VALUE && mst_number(t.s, port) == 25565);
    const int32_t low = t.number("low", MST_INT, 5, 3);
    CHECK(mst_check_number(t.s, low, 1) == MST_ERR_VALUE && error() == "must be at least 3");
}

void test_texts() {
    Store t;
    const int32_t aa = t.text("aa", "off", MST_IGNORE_CASE, {"off", "fxaa", "TAA"});
    const int32_t shadow = t.text("shadow", "MEDIUM", 0, {"LOW", "MEDIUM"});
    const int32_t user = t.text("user", "Player", MST_REQUIRED);
    const int32_t look = t.text("look", "", MST_OPTIONAL);
    const int32_t keys = t.text("keys", nullptr, 0, {}, MST_LISTS);
    CHECK(mst_set_text(t.s, aa, "taa") == (MST_CHANGED | MST_ADJUSTED) && t.str(aa) == "TAA");
    CHECK(mst_set_text(t.s, aa, "msaa") == (MST_CHANGED | MST_ADJUSTED) && t.str(aa) == "off");
    CHECK(mst_set_text(t.s, shadow, "LOW") == MST_CHANGED);
    CHECK(mst_set_text(t.s, shadow, "low") == (MST_CHANGED | MST_ADJUSTED) && t.str(shadow) == "MEDIUM");
    CHECK(mst_check_text(t.s, shadow, "low") == MST_ERR_VALUE && error() == "must be one of LOW, MEDIUM");
    CHECK(mst_check_text(t.s, shadow, "LOW") == MST_OK);
    CHECK(mst_set_text(t.s, user, "Zo\xC3\xAB") == MST_CHANGED && t.str(user) == "Zo\xC3\xAB");
    CHECK(mst_set_text(t.s, user, " \t") == (MST_CHANGED | MST_ADJUSTED) && t.str(user) == "Player");
    CHECK(mst_check_text(t.s, user, " ") == MST_ERR_VALUE);
    CHECK(mst_set_text(t.s, look, "  ") == MST_ADJUSTED && t.str(look).empty());
    CHECK(mst_set_text(t.s, keys, R"({"ok": ["key:1", 5, "pad:0"], "bad": 3, "none": []})") == MST_CHANGED);
    CHECK(t.str(keys) == R"({"ok":["key:1","pad:0"],"none":[]})");
    CHECK(mst_set_text(t.s, keys, "[]") == MST_ERR_VALUE && mst_set_text(t.s, keys, "{") == MST_ERR_VALUE);
    CHECK(mst_set_text(t.s, keys, nullptr) == MST_ERR_ARG && mst_set_number(t.s, keys, 1) == MST_ERR_ARG);
}

void test_changes() {
    Store t;
    const int32_t a = t.number("a", MST_INT, 1);
    const int32_t b = t.number("b", MST_INT, 1);
    const int32_t c = t.number("c", MST_INT, 1);
    int32_t out[3] = {-1, -1, -1};
    CHECK(mst_revision(t.s) == 0 && mst_changed(t.s, 0, out, 3) == 0);
    mst_set_number(t.s, c, 2);
    mst_set_number(t.s, a, 2);
    mst_set_number(t.s, b, 1);  // the same value
    CHECK(mst_revision(t.s) == 2 && mst_changed(t.s, 0, out, 3) == 2 && out[0] == a && out[1] == c);
    CHECK(mst_changed(t.s, 1, out, 3) == 1 && out[0] == a);
    CHECK(mst_changed(t.s, 0, nullptr, 0) == 2 && mst_changed(t.s, 0, nullptr, 1) == MST_ERR_ARG);
    const int64_t before = mst_revision(t.s);
    CHECK(t.read(R"({"a": 2, "b": 7, "c": 8})") == 0);
    CHECK(mst_changed(t.s, before, out, 3) == 2 && out[0] == b && out[1] == c);
}

void test_reading() {
    Store t;
    const int32_t on = t.number("on", MST_BOOL, 0);
    const int32_t fps = t.number("fps", MST_INT, 240, 30, 260);
    const int32_t reach = t.number("reach", MST_INT, 128, 64, 384, 32);
    const int32_t scale = t.number("scale", MST_FLOAT, 1, 0.5, 2);
    const int32_t aa = t.text("aa", "off", MST_IGNORE_CASE, {"off", "fxaa"});
    const int32_t user = t.text("user", "Player", MST_REQUIRED);
    CHECK(t.read("\xEF\xBB\xBF{\"on\": true, \"fps\": 120.7, \"reach\": 150, \"scale\": 1, \"aa\": \"FXAA\", \"gone\": [1]}") == 0);
    CHECK(mst_number(t.s, on) == 1 && mst_number(t.s, fps) == 120 && mst_number(t.s, reach) == 160 && t.str(aa) == "fxaa");
    CHECK(t.problems().empty());
    // Every bad value is refused by itself; null and missing keys leave the setting alone.
    CHECK(t.read(R"({"on": 1, "fps": "60", "reach": null, "scale": 1.5, "user": 42})") == 3);
    CHECK(mst_number(t.s, on) == 1 && mst_number(t.s, fps) == 120 && mst_number(t.s, scale) == 1.5 && t.str(user) == "Player");
    CHECK(t.problems() == "on must be true or false; ignored\nfps must be a number; ignored\nuser must be a text; ignored\n");
    CHECK(t.read(R"({"fps": 99999, "aa": "msaa"})") == 2 && mst_number(t.s, fps) == 260 && t.str(aa) == "off");
    CHECK(t.problems() == "fps must be between 30 and 260; using 260\naa must be one of off, fxaa; using off\n");
    CHECK(t.read(R"({"fps": 5000000000, "scale": 1e999, "user": "a\u0000b"})") == 3);
    CHECK(mst_number(t.s, fps) == 260 && mst_number(t.s, scale) == 1.5 && t.str(user) == "Player");
    CHECK(t.read(R"({"fps": 60, "fps": 90})") == 0 && mst_number(t.s, fps) == 90);  // the last one counts
    const int64_t before = mst_revision(t.s);
    CHECK(t.read("[1, 2]") == MST_ERR_DATA && t.read("{\"fps\": 30,") == MST_ERR_DATA && t.read("") == MST_ERR_DATA);
    CHECK(mst_read(t.s, nullptr, 0) == MST_ERR_ARG && mst_revision(t.s) == before);
}

void test_writing() {
    Store t;
    t.number("on", MST_BOOL, 1);
    t.number("size", MST_INT, -7);
    t.number("volume", MST_FLOAT, static_cast<double>(0.6F));
    t.text("user", "a \"b\"\n\xC3\xAB");
    const int32_t look = t.text("look", "", MST_OPTIONAL);
    const int32_t keys = t.text("keys", nullptr, MST_OMIT_DEFAULT, {}, MST_LISTS);
    const int32_t old = t.text("old", "", MST_OPTIONAL | MST_RETIRED);
    const std::string start = "{\n  \"on\" : true,\n  \"size\" : -7,\n  \"volume\" : 0.6,\n  \"user\" : \"a \\\"b\\\"\\n\xC3\xAB\",\n";
    CHECK(t.written() == start + "  \"look\" : null\n}");
    CHECK(t.read(R"({"look": "x", "keys": {"ui.submit": ["key:257", "pad:0"], "none": []}, "old": "HAT"})") == 0);
    CHECK(t.str(old) == "HAT");
    CHECK(t.written() == start + "  \"look\" : \"x\",\n  \"keys\" : {\n    \"ui.submit\" : [ \"key:257\", \"pad:0\" ],\n    \"none\" : [ ]\n  }\n}");
    const std::string text = t.written();
    mst_reset(t.s, look);
    mst_reset(t.s, keys);
    CHECK(t.read(text) == 0 && t.written() == text);
}

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return {s.begin(), s.end()};
}

void test_files() {
    const fs::path dir = fs::temp_directory_path() / fs::path(u8"mason_settings_t\u00EBst");
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path file = dir / "settings.json";
    Store t;
    const int32_t fps = t.number("fps", MST_INT, 240);
    CHECK(mst_load(t.s, utf8(file).c_str()) == MST_ERR_MISSING);
    CHECK(mst_load(t.s, utf8(dir).c_str()) == MST_ERR_IO);
    mst_set_number(t.s, fps, 77);
    CHECK(mst_save(t.s, utf8(file).c_str()) == MST_OK && content(file) == mst_write(t.s));
    mst_reset(t.s, fps);
    CHECK(mst_load(t.s, utf8(file).c_str()) == 0 && mst_number(t.s, fps) == 77);
    mst_set_number(t.s, fps, 78);
    CHECK(mst_save(t.s, utf8(file).c_str()) == MST_OK && content(file) == mst_write(t.s));  // over an existing one
    CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator()) == 1);        // nothing left beside it
    CHECK(mst_save(t.s, utf8(dir / "no" / "settings.json").c_str()) == MST_ERR_IO && !error().empty());
#ifndef _WIN32
    const fs::path link = dir / "link.json";
    fs::create_symlink(file, link);
    mst_set_number(t.s, fps, 79);
    CHECK(mst_save(t.s, utf8(link).c_str()) == MST_OK && fs::is_symlink(link) && content(file) == mst_write(t.s));
#endif
    fs::remove_all(dir);
}

}  // namespace

int main() {
    test_declarations();
    test_numbers();
    test_texts();
    test_changes();
    test_reading();
    test_writing();
    test_files();
    if (failures == 0) std::puts("settings: all checks passed");
    return failures == 0 ? 0 : 1;
}
