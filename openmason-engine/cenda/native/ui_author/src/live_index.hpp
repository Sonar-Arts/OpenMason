// Which open documents a change of an asset reaches: directly, and through the components they use. One thread.
#pragma once

#include "assets.hpp"

namespace mason::ui::author {

class LiveIndex {
public:
    // Follows a document from now on; again after its table changed. An asset the project does not have is watched for
    // too, wherever it would be found. `project`: null for none.
    void track(const Archive& doc, const Project* project);
    void untrack(const std::string& document) { documents_.erase(document); }

    // The documents to refresh.
    Ids asset_changed(const std::string& id) const { return dependents({id}); }
    Ids file_changed(const std::string& project_path) const;

private:
    struct Tracked {
        Ids assets;
        std::map<std::string, Ids> files;  // the assets at a path of the project
    };
    Ids dependents(const Ids& assets) const;

    std::map<std::string, Tracked> documents_;  // by id, which is a component's asset id too
};

}  // namespace mason::ui::author
