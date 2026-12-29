// .omsc: a scene, which is models placed in a space, and how it was looked at.
//
// A ZIP archive: manifest.json, and models/<id>/model.omo once for every model that is placed. A model is recorded twice, by the path of
// its file and with its bytes: the file is used when it is there, so that edits to it reach the scene; the bytes make the scene
// whole without it. In a file a model's id is the start of the SHA-256 of its bytes. While a scene is open it may be any text.
//
// Version 1.0. A reader never looks at the version; what is missing gets its default, and what is unknown is kept for the next write.
#pragma once

#include "omformat/zip_archive.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cenda::omformat::omsc {

inline constexpr std::string_view kVersion = "1.0", kExtension = ".omsc", kUntitled = "Untitled Scene";

struct ModelRef {
    std::string id;
    std::optional<std::string> path;         // relative to the project, or absolute; none: it was only ever inside
    std::optional<std::string> source_name;  // its file's name, for writing it out again
    std::string file;                        // the entry its bytes are in
    std::string checksum;                    // SHA-256 in hex, "" for none
    std::int64_t size = 0;
};

struct Transform {
    std::array<float, 3> position{}, rotation{}, scale{1, 1, 1};  // degrees, about X, then Y, then Z
    friend bool operator==(const Transform&, const Transform&) = default;
};

struct Instance {
    std::string id, name, model;  // model: the ModelRef's id
    Transform placed;
    bool visible = true, locked = false;
    friend bool operator==(const Instance&, const Instance&) = default;
};

struct Camera {
    std::string mode = "ARCBALL";  // or FIRST_PERSON
    float distance = 10, pitch = 20, yaw = 45, fov = 45;
    std::array<float, 3> target{};
};

struct View {
    std::int32_t view_mode = 0, render_mode = 0;
    bool grid = true, axes = true, unrendered = false, vertices = false, gizmo = true, snap = false;
    float snap_step = 0.25f;
};

struct Document {
    std::string version{kVersion}, name{kUntitled};
    std::optional<std::string> author, description, created, saved;  // times: ISO, local
    std::vector<ModelRef> models;
    std::vector<Instance> instances;  // in the order they are listed
    std::optional<Camera> camera;
    std::optional<View> view;
    std::vector<std::pair<std::string, std::string>> unknown;  // members of the manifest, with their JSON
    bool crlf = false;                                         // how its lines end

    const ModelRef* model(std::string_view id) const;
};

struct Scene {
    Document document;
    std::map<std::string, std::vector<std::byte>, std::less<>> models;  // the bytes, by id; one may be missing
    std::vector<ZipEntry> unknown;                                      // other files in the archive
    std::vector<std::string> warnings;                                  // what was wrong with it and is no reason not to open it
};

// The manifest alone. Throws format_error for what is no scene: not JSON, an id that is empty or there twice, an instance of a model
// that is not listed.
Document read_manifest(std::string_view json);
std::string write_manifest(const Document& document);

Scene read(std::span<const std::byte> archive);  // throws format_error

// The archive. The ids of the models may be anything; models with the same bytes become one, under the first one's names. One without
// bytes stays in the list as it is, so that a scene whose models cannot be found is still whole when they are back.
// Throws format_error when an instance has no model.
std::vector<std::byte> write(const Scene& scene);

std::string checksum(std::span<const std::byte> data);  // SHA-256, lower-case hex

}  // namespace cenda::omformat::omsc
