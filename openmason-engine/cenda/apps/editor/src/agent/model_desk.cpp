#include "agent/model_desk.hpp"

#include "agent/args.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

template <typename Row>
int place_of(const std::vector<Row>& rows, std::string_view given) {
    auto at = std::ranges::find(rows, given, &Row::id);
    if (at == rows.end()) at = std::ranges::find(rows, given, &Row::name);
    return at == rows.end() ? -1 : static_cast<int>(at - rows.begin());
}

template <typename Row>
std::size_t named(const std::vector<Row>& rows, std::string_view given, std::string_view kind, std::string_view list_tool) {
    if (const int at = place_of(rows, given); at >= 0) return static_cast<std::size_t>(at);
    std::vector<std::string> known;
    for (const Row& r : rows) known.push_back(r.name);
    throw unknown_entity(kind, given, known, list_tool);
}

}  // namespace

std::shared_ptr<MeshDocument> need_model(ModelDesk* desk) {
    if (!desk) throw Refusal("Editor not initialized");
    if (desk->busy()) throw Refusal("busy: somebody is dragging or cutting in the model editor — try again when it is done");
    auto m = desk->model();
    if (!m) throw Refusal("No model is open — model_new or model_open first");
    return m;
}

std::size_t part_named(const MeshState& s, std::string_view given) { return named(s.parts, given, "part", "list_parts"); }
std::size_t bone_named(const MeshState& s, std::string_view given) { return named(s.bones, given, "bone", "bone_list"); }
std::size_t socket_named(const MeshState& s, std::string_view given) { return named(s.sockets, given, "socket", "attach_list"); }
int find_part(const MeshState& s, std::string_view given) { return place_of(s.parts, given); }
int find_bone(const MeshState& s, std::string_view given) { return place_of(s.bones, given); }

}  // namespace mason::editor::agent
