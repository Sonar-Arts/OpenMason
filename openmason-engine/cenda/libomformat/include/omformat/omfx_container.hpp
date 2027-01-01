// A game's own container for FX: a zip of a manifest the game describes, and every file of the .omfx but its manifest. So a
// game takes in whatever the engine can author, and what the engine does not know of comes back as it was.
#pragma once

#include "omformat/omfx.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cenda::omformat::omfx {

struct Container {
    std::string extension;   // ".sbfx"
    std::string name_space;  // of the ids of FX that have none
    // The manifest's fields in their order. A text that begins with '$' is one of kWords and stands for what the FX has there.
    using Constant = std::variant<std::string, std::int64_t, double, bool>;
    std::vector<std::pair<std::string, Constant>> manifest;

    static constexpr std::string_view kWords[] = {"$id", "$objectId", "$author", "$format", "$formatVersion", "$checksum"};
};

// {"extension", "namespace", "manifest": {field: constant or word}}; format_error says what is wrong.
Container read_container_description(std::string_view json);

// The id a game knows an FX by: itself when it has a namespace, else "<namespace>:<id>" in lower case, with '_' for anything but
// letters and digits. Throws std::invalid_argument for one that cannot be.
std::string object_id(const std::string& fx, const std::string& name_space);

struct ContainedFx {
    std::string object_id;  // the FX's own id when the container has none
    Document document;
};
// format_error says why not: a damaged or foreign file, a manifest that says something else, a checksum that does not match.
ContainedFx read_container(const Container& container, std::span<const std::byte> file, const EffectCheck& check = {});
Bytes write_container(const Container& container, const Document& document);

}  // namespace cenda::omformat::omfx
