// The Model workspace, as tools see it.
#pragma once

#include "model/mesh_document.hpp"
#include "model/mesh_rig.hpp"

#include <functional>
#include <memory>

namespace mason::editor::agent {

class ModelDesk {
public:
    virtual ~ModelDesk() = default;

    // What is in front there; null: nothing is open. Edits go through MeshDocument::edit, one step each.
    virtual std::shared_ptr<MeshDocument> model() = 0;
    // Somebody holds a drag or a tool: nothing else may edit now.
    virtual bool busy() = 0;

    struct Choice {
        std::vector<std::string> parts;  // ids; the last is the active one
        std::string bone, socket;        // ids; "" = none
    };
    virtual Choice choice() = 0;
    virtual void choose(const Choice& c) = 0;
    // What the picture shows of its shape keys and vertex groups; null: there is no picture.
    virtual ShapePreview* preview() { return nullptr; }

    virtual void create() = 0;  // a new model with one block, in front
    virtual bool open(const fs::path& file, std::string* error) = 0;
    // Something new from the bytes of an .omo, in front.
    virtual bool create(const std::string& name, std::string_view omo, std::string* error) = 0;
    // An agent wrote its file: whoever shows files or uses this one wants to know.
    virtual void saved(const MeshDocument& d) { (void)d; }
};

// The one that is open, for a tool that needs one. Throws Refusal, also while somebody holds a drag.
std::shared_ptr<MeshDocument> need_model(ModelDesk* desk);
// By its id, or its name; its place in the state. Throws Refusal, which lists them.
std::size_t part_named(const MeshState& s, std::string_view id_or_name);
std::size_t bone_named(const MeshState& s, std::string_view id_or_name);
std::size_t socket_named(const MeshState& s, std::string_view id_or_name);
// The same, for tools that say something else; -1: none.
int find_part(const MeshState& s, std::string_view id_or_name);
int find_bone(const MeshState& s, std::string_view id_or_name);

}  // namespace mason::editor::agent
