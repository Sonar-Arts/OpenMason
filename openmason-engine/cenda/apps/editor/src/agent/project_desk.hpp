// The project hub and the open project, as tools see them.
#pragma once

#include "core/files.hpp"

#include <optional>
#include <string>
#include <vector>

namespace mason::editor::agent {

class ProjectDesk {
public:
    virtual ~ProjectDesk() = default;

    struct Now {
        bool hub = false, open = false;
        std::string name, target;
        fs::path path;
        bool unsaved_project = false, unsaved_model = false;
        bool unsaved_other = false;  // any other document
    };
    virtual Now now() = 0;
    virtual fs::path folder() = 0;  // where projects are made

    struct Template {
        std::string id, name, description, category, target;  // target "": none of its own
    };
    virtual std::vector<Template> templates() = 0;
    struct Target {
        std::string id, name;
        bool standard = false;
    };
    virtual std::vector<Target> targets() = 0;
    struct Known {
        std::string name;
        fs::path path;
        std::string last_opened;
    };
    virtual std::vector<Known> recent() = 0;
    virtual std::vector<Known> in_folder() = 0;

    // Both throw away what is not saved: ask before. create: the file it wrote, nothing when it could not. target "": none.
    virtual std::optional<fs::path> create(const std::string& name, const fs::path& folder, const std::string& template_id, const std::string& target) = 0;
    virtual bool open(const fs::path& file) = 0;
};

}  // namespace mason::editor::agent
