// What is wrong with the parts of an asset, and what an embedded character says (asset_document.hpp).
#include "asset/asset_document.hpp"

#include "asset/container.hpp"
#include "cenda/character.h"
#include "model/model_asset.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mason::editor::asset {

namespace {

template <typename Row>
std::string name_problem(const std::vector<Row>& rows, std::size_t row, const char* what, const char* in_a_text) {
    const std::string name = trimmed(rows[row].name);
    if (name.empty()) return std::string(what) + " " + std::to_string(row + 1) + " has no name.";
    const auto same = [&](const Row& r) { return trimmed(r.name) == name; };
    return std::ranges::count_if(rows, same) > 1 ? std::string("Duplicate ") + in_a_text + " name: " + name : "";
}

}  // namespace

std::string state_problem(const AssetContainer& c, const AssetState& s, std::size_t row) {
    std::string why = name_problem(s.states, row, "State", "state");
    const Part& content = s.states[row].content;
    if (why.empty() && c.states.own() && (!content || content.bytes->empty())) why = "State '" + trimmed(s.states[row].name) + "' has no asset bytes.";
    return why;
}

std::string variant_problem(const AssetState& s, std::size_t row) { return name_problem(s.variants, row, "Variant", "variant"); }

std::string sound_problem(const AssetState& s, std::size_t row) {
    const Sound& sound = s.sounds[row];
    const std::string event = trimmed(sound.event), resource = trimmed(sound.resource);
    if (event.empty()) return "Sound " + std::to_string(row + 1) + " has no event name.";
    const std::string whose = "Sound '" + event + "' ";
    if (sound.embedded) {
        if (!sound.sample || sound.sample.bytes->empty()) return whose + "has no audio file picked.";
    } else {
        if (resource.empty()) return whose + "has no resource path.";
        if (!resource.starts_with('/')) return whose + "resource path must be absolute (start with /), e.g. /sounds/GrassWalk.wav.";
    }
    if (!(sound.volume > 0)) return whose + "volume must be > 0.";
    if (!std::isfinite(sound.volume) || !std::isfinite(sound.pitch_min) || !std::isfinite(sound.pitch_max)) return whose + "volume and pitch must be finite numbers.";
    if (sound.variation && (!(sound.pitch_min > 0) || sound.pitch_max < sound.pitch_min)) return whose + "pitch range must satisfy 0 < min <= max.";
    return "";
}

std::string character_problem(const AssetState& s) {
    if (!s.character) return "";
    const CharacterReport report = check_character(s.character.bytes, s.content.bytes);
    if (!report.unreadable.empty()) return "Character: " + report.unreadable;
    return report.errors.empty() ? "" : "Character does not fit the model: " + report.errors.front();
}

namespace {

// What the engine's checks are called in the texts, by their number (CC_CHECK_*).
constexpr const char* kChecks[] = {"OTHER",           "NO_SKELETON",       "HASH_MISMATCH",   "UNKNOWN_JOINT",    "JOINT_MISSING",      "JOINT_ADDED",
                                   "JOINT_REPARENTED", "JOINT_KIND_CHANGED", "JOINT_RENAMED",   "CHAIN_ORDER",      "CHAIN_GOAL",         "LIMIT_INVERTED",
                                   "METRIC_NEGATIVE", "REQUIRED_MISSING",  "DUPLICATE_JOINT", "HIERARCHY_ORDER",  "MIRROR_ASYMMETRIC",  "SIDE_MISMATCH",
                                   "UNKNOWN_ROLE",    "PROFILE_MISMATCH",  "SIDE_FROM_GEOMETRY", "PROMOTED",      "FACING"};

void compare(const cc_char* character, const std::string& omo, CharacterReport& out) {
    const ModelAsset model = load_model(omo, Bare::no);
    const Handle<cc_report, cc_report_destroy> report(cc_char_check(character, model.rig.get()));
    if (!report) throw std::runtime_error(cc_last_error());
    for (int i = 0; i < cc_report_count(report.get()); ++i) {
        std::int32_t severity = 0, code = 0;
        const char *subject = nullptr, *message = nullptr;
        if (cc_report_get(report.get(), i, &severity, &code, &subject, &message) < 0) throw std::runtime_error(cc_last_error());
        const std::string about = subject == nullptr ? "" : subject;
        const char* const name = code > 0 && code < static_cast<int>(std::size(kChecks)) ? kChecks[code] : kChecks[0];
        const std::string line = name + (trimmed(about).empty() ? "" : " " + about) + ": " + (message == nullptr ? "" : message);
        (severity == CC_SEVERITY_ERROR ? out.errors : out.warnings).push_back(line);
    }
}

}  // namespace

CharacterReport check_character(const Blob& omchar, const Blob& omo) {
    CharacterReport out;
    if (!omchar) return out;
    try {
        if (omchar->empty()) throw std::runtime_error("empty .omchar");
        const Handle<cc_char, cc_char_destroy> character(cc_char_read(reinterpret_cast<const std::uint8_t*>(omchar->data()), static_cast<std::int64_t>(omchar->size()), nullptr));
        if (!character) throw std::runtime_error(cc_last_error());
        if (omo) compare(character.get(), *omo, out);
        out.profile = cc_char_get_string(character.get(), CC_FIELD_PROFILE);
        out.roles = cc_char_role_count(character.get());
        cc_metrics m{};
        if (cc_char_metrics_get(character.get(), &m) < 0) throw std::runtime_error(cc_last_error());
        out.height = m.height, out.eye_height = m.eye_height, out.width = m.width, out.hip_height = m.hip_height;
        for (int i = 0; i < cc_char_socket_count(character.get()); ++i) {
            const char* name = nullptr;
            if (cc_char_socket_get(character.get(), i, &name, nullptr, nullptr, nullptr, nullptr) >= 0) out.sockets.emplace_back(name);
        }
    } catch (const std::exception& e) {
        out = {};
        out.unreadable = e.what();
    }
    return out;
}

}  // namespace mason::editor::asset
