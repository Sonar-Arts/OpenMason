// The steps of documents that belong to a project (UiDocProjectSteps): the answer also has what changed in its folder, "+file:digest" and "-file".
#pragma once

#include "editor_uidoc_steps.hpp"
#include "uidoc/project.hpp"

#include <chrono>

namespace mason::editor::uidoc::replay {

class ProjectSteps : public Steps {
public:
    ProjectSteps() {
        fs::create_directories(base_);
        base_ = fs::canonical(base_);  // as documents call their files
        folder = base_ / "project";
        fs::create_directories(folder);
    }
    ~ProjectSteps() override {
        std::error_code ec;
        fs::remove_all(base_, ec);
    }
    ProjectSteps(const ProjectSteps&) = delete;
    ProjectSteps& operator=(const ProjectSteps&) = delete;

protected:
    fs::path folder;
    const Game* game = nullptr;  // the active one
    ProjectContext project{[this] { return open_ ? folder : fs::path{}; }, [this] { return game; }};
    fs::path beside(const char* name) const { return base_ / name; }  // the project's folder

    void show(const std::string& name, DocPtr d) override {
        d->set_folder(project.folder());
        Steps::show(name, std::move(d));
    }

    std::string state() override {
        std::string out = Steps::state();
        std::map<std::string, std::string> now;
        for (const auto& e : fs::recursive_directory_iterator(folder)) {
            if (e.is_regular_file()) now[to_utf8(fs::relative(e.path(), folder).generic_u8string())] = digest(bytes_of(e.path()));
        }
        for (const auto& [file, what] : now) {
            if (const auto was = files_.find(file); was == files_.end() || was->second != what) out += " +" + file + ":" + what;
        }
        for (const auto& [file, what] : files_) {
            if (!now.contains(file)) out += " -" + file;
        }
        files_ = std::move(now);
        return out;
    }

    std::optional<std::string> step(const Words& s) override {
        const std::string& what = s[0];
        if (what == "fetch") put(s[2], bytes_of(fixture(s[1])));
        else if (what == "write") put(s[1], s[2]);
        else if (what == "gone") fs::remove(folder / author::path_from(s[1]));
        else if (what == "noproject") open_ = false;
        else if (what == "project") open_ = true;
        else return Steps::step(s);
        project.entries(true);
        return std::nullopt;
    }

    // Without where the project happens to be.
    std::string tidy(std::string text) const {
        const std::string here = to_utf8(folder);
        for (std::size_t at = 0; (at = text.find(here, at)) != std::string::npos;) text.replace(at, here.size(), "<project>");
        std::ranges::replace(text, '\\', '/');
        return text;
    }

private:
    void put(const std::string& relative, const std::string& bytes) const {
        const fs::path file = folder / author::path_from(relative);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << bytes;
    }

    fs::path base_ = fs::temp_directory_path() / ("mason-uidoc-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    bool open_ = true;
    std::map<std::string, std::string> files_;
};

}  // namespace mason::editor::uidoc::replay
