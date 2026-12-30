// The windows for a game's asset containers (src/app/asset), as tools see them: one document of each file type is open at a time, and what an agent does
// with it is an edit like any other. With them the game's objects, and what its plugin says about them.
#pragma once

#include "asset/asset_document.hpp"

#include <memory>

namespace mason::editor::agent {

class AssetDesk {
public:
    virtual ~AssetDesk() = default;

    virtual const Contributions& known() = 0;
    virtual const GameTargets& targets() = 0;
    virtual asset::ObjectIndex& objects() = 0;
    virtual asset::Forms* forms() = 0;  // null: the plugins' scripts do not run, and then nothing can be opened either
    virtual fs::path project() = 0;     // its folder; "" = none

    // Null: nothing of this type is open.
    virtual std::shared_ptr<asset::AssetDocument> document(std::string_view file_type) = 0;
    // Instead of what is open there, unsaved or not: whoever calls it has asked.
    virtual bool open(const fs::path& file, std::string* error) = 0;
    virtual void show(std::string_view file_type) = 0;  // its window, after an edit
    virtual void saved(const asset::AssetDocument& d) = 0;  // it was: whoever shows its file has to know
    virtual void files_changed() = 0;                       // others of the game's were written
};

}  // namespace mason::editor::agent
