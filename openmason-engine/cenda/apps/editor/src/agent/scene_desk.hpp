// The scene viewer, as tools see it.
#pragma once

#include "model/scene_document.hpp"

namespace mason::editor::agent {

class SceneDesk {
public:
    virtual ~SceneDesk() = default;

    // What is in front there, and what is chosen in it; there is always one. Edits are its own methods, one step each.
    virtual std::shared_ptr<SceneDocument> scene() = 0;
    virtual SceneSelection& chosen() = 0;
    // Somebody holds a drag: nothing else may edit now.
    virtual bool busy() = 0;
    virtual fs::path project() const = 0;  // its folder; empty: none is open

    // Both come beside what is open, and to the front.
    virtual void create() = 0;
    virtual bool open(const fs::path& file, std::string* error) = 0;
    virtual void saved(const SceneDocument&) {}  // its file was written

    // The camera, so that all of it can be seen.
    virtual void look_at_chosen() = 0;
    virtual void look_at_all() = 0;
};

}  // namespace mason::editor::agent
