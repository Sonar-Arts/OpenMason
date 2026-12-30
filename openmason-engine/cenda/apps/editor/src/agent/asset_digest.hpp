// The model or texture in one of a game's assets, read for tools: its parts as polygons with their winding, its materials, its pictures. Read once and then
// kept for the next calls about the same file. Any thread.
#pragma once

#include "agent/asset_catalog.hpp"
#include "agent/winding_report.hpp"
#include "asset/asset_state.hpp"
#include "omformat/omo.hpp"

#include <array>
#include <memory>

namespace mason::editor::agent {

struct AssetDigest {
    GameAsset asset;
    std::string state, variant;  // "" = its usual look
    bool model = false;
    asset::Blob bytes;           // the .omo, or the .omt of one without a model

    struct Face {
        int id = 0;
        std::vector<std::int32_t> corners;
    };
    struct Part {
        std::string id, name;
        std::optional<std::string> parent;
        bool visible = true;
        std::vector<float> positions;
        std::vector<Face> faces;  // by id
        std::array<float, 3> low{}, high{};
        WindingReport winding;
    };
    cenda::omformat::omo::Document omo;  // of a model
    std::vector<Part> parts;
    std::map<int, cenda::omformat::omo::FaceMapping> mappings;

    const Part& part(const std::string& name_or_id, const std::string& list_tool) const;  // throws Refusal
    const std::vector<cenda::omformat::omo::Material>& materials() const;
    cenda::omformat::RgbaImage picture_of(int material) const;  // throws Refusal
    // Of this material; without one the only one there is, or the texture. Throws Refusal.
    cenda::omformat::RgbaImage picture(std::optional<int> material, const std::string& summary_tool) const;
};
using DigestPtr = std::shared_ptr<const AssetDigest>;

// What "asset", "state" and "variant" of the arguments name. Throws Refusal.
DigestPtr digest_of(const AssetScope& s, const Value& args);
// The model alone, to open it. The same names; other words when there is none.
struct AssetModel {
    GameAsset asset;
    asset::Blob omo;
};
AssetModel model_of(const AssetScope& s, const Value& args);

}  // namespace mason::editor::agent
