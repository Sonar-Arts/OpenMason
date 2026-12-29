// A custom module as somebody edits it. The engine's module only holds finished graphs, every input linked and the nodes in the
// order they run in; on the way there nodes were just dropped, links pulled off, circles not taken apart yet. A draft holds any of
// that, and where the nodes lie. `lower` makes a module of it, or says what is missing, node by node.
#pragma once

#include "fx/names.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mason::editor::fx {

struct DraftNode {
    std::string id;
    omfx::Op op = omfx::Op::constant;
    std::vector<std::string> inputs;  // as many as the operator takes; "" = nothing is linked
    std::vector<float> values;
    std::optional<std::string> attribute;
    float x = 0, y = 0;
    bool operator==(const DraftNode&) const = default;
};

using Problems = std::map<std::string, std::string>;        // by node, "" = the whole graph
using NodePlaces = std::map<std::string, std::pair<float, float>>;

struct GraphDraft {
    static constexpr float kColumn = 210, kRow = 92;  // between nodes that have no place yet

    std::string name;  // the module's
    std::vector<DraftNode> nodes;  // in the order they were made
    bool operator==(const GraphDraft&) const = default;

    static GraphDraft empty(std::string name);  // with one source, so that it is a module
    static GraphDraft of(const omfx::Module& module, const NodePlaces& places);

    const DraftNode* node(std::string_view id) const;
    NodePlaces places() const;

    // Edits. What cannot be throws std::invalid_argument, and nothing changes.
    std::string add(omfx::Op op, float x, float y);  // returns its id
    void remove(const std::string& id);               // what read it is not linked any more
    void link(const std::string& from, const std::string& to, int input);
    void unlink(const std::string& to, int input);
    void move(const std::string& id, float x, float y);
    void set_values(const std::string& id, std::vector<float> values);
    void set_attribute(const std::string& id, const std::string& attribute);
    void set_op(const std::string& id, omfx::Op op);  // keeps the inputs that still fit
    void rename(const std::string& id, const std::string& to);

    struct Lowered {
        std::optional<omfx::Module> module;
        Problems problems;  // why there is none
    };
    // Types that do not match are only found when the effect is compiled.
    Lowered lower() const;

private:
    DraftNode& at(std::string_view id);
};

// Ready ones, for "+ Add module".
omfx::Module curl_noise_velocity(float strength, float frequency, float drift);
omfx::Module attractor(float x, float y, float z, float strength);
omfx::Module pulsing_rate(float hz);
omfx::Module builtin_module(const std::string& name);

}  // namespace mason::editor::fx
