// The .omsc codec as C functions (mason/scene_file.h).

#include "mason/scene_file.h"

#include "omformat/omsc.hpp"

#include <exception>
#include <memory>
#include <string>

namespace omsc = cenda::omformat::omsc;

struct msn_scene {
    omsc::Scene scene;
    std::string manifest;
    std::vector<std::byte> archive;
};

namespace {

thread_local std::string t_error;

// What it returns, or `otherwise` with the reason in t_error.
template <typename T, typename Do>
T guarded(T otherwise, Do&& what) {
    try {
        return what();
    } catch (const std::exception& e) {
        t_error = e.what();
    } catch (...) {
        t_error = "unknown error";
    }
    return otherwise;
}

std::span<const std::byte> bytes_of(const void* data, std::int64_t size) {
    if (!data || size < 0) throw cenda::omformat::format_error("no bytes");
    return {static_cast<const std::byte*>(data), static_cast<std::size_t>(size)};
}

}  // namespace

extern "C" {

int32_t msn_abi_version(void) { return MSN_ABI_VERSION; }
const char* msn_last_error(void) { return t_error.c_str(); }

msn_scene* msn_read(const void* archive, int64_t size) {
    return guarded<msn_scene*>(nullptr, [&] {
        auto s = std::make_unique<msn_scene>();
        s->scene = omsc::read(bytes_of(archive, size));
        return s.release();
    });
}

msn_scene* msn_create(const char* manifest) {
    return guarded<msn_scene*>(nullptr, [&] {
        auto s = std::make_unique<msn_scene>();
        s->scene.document = omsc::read_manifest(manifest ? manifest : "");
        return s.release();
    });
}

void msn_destroy(msn_scene* scene) { delete scene; }

const char* msn_manifest(msn_scene* scene) {
    return guarded<const char*>(nullptr, [&] {
        if (!scene) throw cenda::omformat::format_error("no scene");
        scene->manifest = omsc::write_manifest(scene->scene.document);
        return scene->manifest.c_str();
    });
}

const void* msn_model(const msn_scene* scene, const char* id, int64_t* size) {
    if (size) *size = 0;
    if (!scene || !id) return nullptr;
    const auto it = scene->scene.models.find(std::string_view(id));
    if (it == scene->scene.models.end()) return nullptr;
    if (size) *size = static_cast<int64_t>(it->second.size());
    return it->second.data();
}

const char* msn_warning(const msn_scene* scene, int32_t index) {
    if (!scene || index < 0 || static_cast<std::size_t>(index) >= scene->scene.warnings.size()) return nullptr;
    return scene->scene.warnings[static_cast<std::size_t>(index)].c_str();
}

int32_t msn_set_model(msn_scene* scene, const char* id, const void* bytes, int64_t size) {
    return guarded<int32_t>(-1, [&] {
        if (!scene || !id) throw cenda::omformat::format_error("no scene or no id");
        const auto data = bytes_of(bytes, size);
        scene->scene.models[id] = {data.begin(), data.end()};
        return 0;
    });
}

const void* msn_write(msn_scene* scene, int64_t* size) {
    if (size) *size = 0;
    return guarded<const void*>(nullptr, [&]() -> const void* {
        if (!scene) throw cenda::omformat::format_error("no scene");
        scene->archive = omsc::write(scene->scene);
        if (size) *size = static_cast<int64_t>(scene->archive.size());
        return scene->archive.data();
    });
}

}  // extern "C"
