// The .omsc codec through its C functions (msn_*, OpenMason #207): what is missing gets its default, what is unknown stays, and what
// contradicts itself is refused.

#include "mason/scene_file.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

struct Scene {
    msn_scene* s;
    explicit Scene(msn_scene* scene) : s(scene) {}
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    ~Scene() { msn_destroy(s); }
    std::string manifest() const {
        const char* const m = msn_manifest(s);
        return m ? m : "";
    }
    std::string model(const char* id) const {
        std::int64_t size = 0;
        const void* const data = msn_model(s, id, &size);
        return data ? std::string(static_cast<const char*>(data), static_cast<std::size_t>(size)) : "none";
    }
    std::string archive() const {
        std::int64_t size = 0;
        const void* const data = msn_write(s, &size);
        return data ? std::string(static_cast<const char*>(data), static_cast<std::size_t>(size)) : "";
    }
};

Scene read(const std::string& archive) { return Scene(msn_read(archive.data(), static_cast<std::int64_t>(archive.size()))); }

bool refused(const char* manifest) {
    const Scene s(msn_create(manifest));
    return !s.s && *msn_last_error();
}

constexpr const char* kTwo = R"({"sceneName":"A \"fair\"\n\u00fc","author":"me","models":[
    {"modelId":"one","path":"Well.omo","sourceName":"Well.omo","file":"x"},{"modelId":"two","path":null,"file":"y"},{"modelId":"other","path":"Lamp.omo","file":"z"}],
    "instances":[{"id":"a","name":"Well","modelId":"one","transform":{"posX":1.5,"scaleY":-2}},{"id":"b","name":" ","modelId":"two","visible":false,"locked":true},
    {"id":"c","name":"Lamp","modelId":"other","transform":{"posX":0,"scaleX":1.0}}],
    "camera":{"distance":3,"pitch":"12.5"},"viewport":{"gridVisible":false},"lights":[{"kind":"sun","power":1.250}]})";

void defaults() {
    const Scene s(msn_create("{}"));
    CHECK(s.s);
    CHECK(s.manifest() ==
          "{\n  \"version\" : \"1.0\",\n  \"sceneName\" : \"Untitled Scene\",\n  \"author\" : null,\n  \"description\" : null,\n  \"createdAt\" : null,\n"
          "  \"lastSavedAt\" : null,\n  \"models\" : [ ],\n  \"instances\" : [ ],\n  \"camera\" : null,\n  \"viewport\" : null\n}");
    const Scene t(msn_create(kTwo));
    CHECK(t.s);
    const std::string m = t.manifest();
    CHECK(m.contains(R"("mode" : "ARCBALL",
    "distance" : 3.0,
    "pitch" : 12.5,
    "yaw" : 45.0,
    "fov" : 45.0,)"));
    CHECK(m.contains(R"("gridVisible" : false,
    "axesVisible" : true,)"));
    CHECK(m.contains(R"("gridSnappingIncrement" : 0.25)"));
    CHECK(m.contains(R"("posX" : 1.5,
      "posY" : 0.0,)"));
    CHECK(m.contains(R"("scaleY" : -2.0,)"));
    CHECK(m.contains(R"("name" : "Instance",)"));       // a blank one
    CHECK(m.contains("\"modelId\" : \"other\",\n    \"transform\" : null"));  // where everything is
    CHECK(m.contains("\"sceneName\" : \"A \\\"fair\\\"\\n\xC3\xBC\""));
}

void refusals() {
    CHECK(refused("") && refused("[]") && refused("{\"models\""));
    CHECK(refused(R"({"models":[{"modelId":" ","file":"x"}]})"));
    CHECK(refused(R"({"models":[{"modelId":"a"}]})"));
    CHECK(refused(R"({"models":[{"modelId":"a","file":"x"},{"modelId":"a","file":"y"}]})"));
    CHECK(refused(R"({"instances":[{"id":"a","modelId":"b"}]})"));
    CHECK(refused(R"({"models":[{"modelId":"b","file":"x"}],"instances":[{"id":"a","modelId":"b"},{"id":"a","modelId":"b"}]})"));
    CHECK(refused(R"({"models":[{"modelId":"b","file":"x"}],"instances":[{"modelId":"b"}]})"));
    CHECK(!read("junk").s && !read("").s && !msn_read(nullptr, 4));
    CHECK(!msn_manifest(nullptr) && msn_set_model(nullptr, "a", "b", 1) == -1 && !msn_write(nullptr, nullptr));
}

void archives() {
    const Scene s(msn_create(kTwo));
    CHECK(msn_set_model(s.s, "one", "same bytes", 10) == 0 && msn_set_model(s.s, "two", "same bytes", 10) == 0);
    CHECK(msn_set_model(s.s, "other", nullptr, 3) == -1);
    const Scene back = read(s.archive());
    CHECK(back.s);
    if (!back.s) return;
    const std::string m = back.manifest();
    // Named by their bytes, and the same bytes once.
    const std::size_t at = m.find("\"modelId\" : \"") + 13;
    const std::string id = m.substr(at, 16);
    CHECK(id.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(m.contains("\"file\" : \"models/" + id + "/model.omo\"") && m.contains("\"checksum\" : \"" + id) && m.contains("\"size\" : 10"));
    CHECK(back.model(id.c_str()) == "same bytes" && back.model("one") == "none");
    // What has no bytes is still listed, and reading it says so.
    CHECK(m.contains("\"modelId\" : \"other\"") && m.contains("\"path\" : \"Lamp.omo\""));
    CHECK(msn_warning(back.s, 0) && std::string_view(msn_warning(back.s, 0)).contains("other") && !msn_warning(back.s, 1) && !msn_warning(back.s, -1));
    // The unknown stays, and nothing changes any more.
    CHECK(m.contains("\"lights\" : [ {") && m.contains("\"kind\" : \"sun\""));
    const Scene again = read(back.archive());
    CHECK(again.s && again.manifest() == m);
}

}  // namespace

int main() {
    CHECK(msn_abi_version() == MSN_ABI_VERSION);
    defaults();
    refusals();
    archives();
    return failures ? 1 : 0;
}
