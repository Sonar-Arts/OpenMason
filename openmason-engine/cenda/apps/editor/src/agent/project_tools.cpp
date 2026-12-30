#include "agent/args.hpp"
#include "agent/project_desk.hpp"
#include "agent/services.hpp"
#include "core/project.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

std::string safe_name(std::string_view given) {  // the hub's rule
    std::string s(given);
    std::ranges::replace_if(s, [](char c) { return std::string_view("\\/:*?\"<>|").contains(c); }, '_');
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string::npos ? "Untitled" : s.substr(from, to - from + 1);
}

std::string trimmed(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

bool there(const fs::path& p) {
    std::error_code e;
    return fs::exists(p, e);
}

class Projects {
public:
    explicit Projects(const Services& s) : main_(s.main), desk_(*s.projects), gate_(s.files.approvals()) {}

    Reply info() const {
        return main_.run([&]() -> Reply {
            const ProjectDesk::Now n = desk_.now();
            Fields out;
            out.add("screen", n.hub ? "hub" : "editor").add("project_open", n.open);
            if (n.open) out.add("name", n.name).add("path", to_utf8(n.path)).unless_empty("target", n.target);
            return out.add("unsaved_project", n.unsaved_project).add("unsaved_model", n.unsaved_model).add("projects_folder", to_utf8(desk_.folder()));
        });
    }

    Reply list() const {
        return main_.run([&]() -> Reply {
            Array templates, targets;
            for (const auto& t : desk_.templates()) {
                templates.push_back(Fields().add("id", t.id).add("name", t.name).add("description", t.description).add("category", t.category).unless_empty("targetId", t.target));
            }
            for (const auto& t : desk_.targets()) targets.push_back(Object{{"id", t.id}, {"name", t.name}, {"default", t.standard}});
            return Object{{"projects_folder", to_utf8(desk_.folder())}, {"templates", std::move(templates)}, {"targets", std::move(targets)},
                          {"recent", rows(desk_.recent())}, {"in_projects_folder", rows(desk_.in_folder())}};
        });
    }

    Reply create(const Value& args) const {
        const std::string name = safe_name(need_text(args, "name"));
        const fs::path base = normalized(main_.run([&] { return desk_.folder(); }));
        fs::path folder = base / from_utf8(name);
        if (const auto given = text_of(args, "directory")) folder = normalized(base / from_utf8(trimmed(*given)));
        const fs::path file = folder / from_utf8(name + std::string(kProjectExtension));
        if (there(file)) throw Refusal("project_exists: " + to_utf8(file) + " already exists — open it with project_open");
        const std::string wanted = trimmed(text_of(args, "template").value_or(""));
        const std::string target = target_for(wanted, trimmed(text_of(args, "target").value_or("")));

        std::vector<std::string> details{"Project file: " + to_utf8(file)};
        if (!is_inside(folder, base)) details.push_back("The folder is outside the projects folder (" + to_utf8(base) + ").");
        if (unsaved()) details.push_back("The open session has unsaved changes; they will be lost.");
        if (details.size() > 1) {
            if (auto no = confirm(gate_, {"project_create", "An agent asks to create the project '" + name + "'", details}, int_or(args, "timeout_seconds", 0))) return *no;
        }
        const auto written = main_.run([&] { return desk_.create(name, folder, wanted, target); });
        if (!written) {
            return Object{{"opened", false}, {"reason", "write_failed"},
                          {"message", "the project file could not be written to " + to_utf8(file) + " — see the Open Mason log"}};
        }
        return Fields().add("opened", true).add("name", name).add("path", to_utf8(*written)).unless_empty("target", target).add("template", wanted.empty() ? "blank" : wanted);
    }

    Reply open(const Value& args) const {
        const fs::path file = locate(trimmed(need_text(args, "project")));
        if (unsaved()) {
            Approval a{"project_open", "An agent asks to open the project '" + to_utf8(file.stem()) + "'",
                       {"Project file: " + to_utf8(file), "The open session has unsaved changes; they will be lost."}};
            if (auto no = confirm(gate_, std::move(a), int_or(args, "timeout_seconds", 0))) return *no;
        }
        return main_.run([&]() -> Reply {
            if (!desk_.open(file)) {
                return Object{{"opened", false}, {"path", to_utf8(file)}, {"reason", "load_failed"}, {"message", "the project did not open — see the Open Mason log"}};
            }
            const ProjectDesk::Now n = desk_.now();
            return Fields().add("opened", true).add("path", to_utf8(file)).add("name", n.name).unless_empty("target", n.target);
        });
    }

private:
    static Array rows(const std::vector<ProjectDesk::Known>& all) {
        Array out;
        for (const auto& p : all) out.push_back(Fields().add("name", p.name).add("path", to_utf8(p.path)).unless_empty("lastOpened", p.last_opened));
        return out;
    }

    bool unsaved() const {
        const ProjectDesk::Now n = main_.run([&] { return desk_.now(); });
        return n.unsaved_project || n.unsaved_model || n.unsaved_other;
    }

    std::string target_for(const std::string& template_id, const std::string& given) const {
        const auto [templates, targets] = main_.run([&] { return std::pair(desk_.templates(), desk_.targets()); });
        const auto standard = std::ranges::find(targets, true, &ProjectDesk::Target::standard);
        const std::string usual = standard == targets.end() ? "" : standard->id;
        const auto of = std::ranges::find(templates, template_id, &ProjectDesk::Template::id);
        const bool known = template_id.empty() || of != templates.end();
        if (!given.empty()) {
            if (lower(given) != "none" && std::ranges::find(targets, given, &ProjectDesk::Target::id) == targets.end()) {
                throw Refusal("unknown_target: " + given + " — project_list shows the installed targets");
            }
            if (!known) throw Refusal("unknown_template: " + template_id);
            return lower(given) == "none" ? "" : given;
        }
        if (!known) throw Refusal("unknown_template: " + template_id + " — project_list shows the templates");
        return template_id.empty() || of->target.empty() ? usual : of->target;
    }

    // An .omp, a folder with one that is called as it is, or the name of a project the hub knows.
    fs::path locate(const std::string& spelled) const {
        const fs::path given = from_utf8(spelled), base = normalized(main_.run([&] { return desk_.folder(); }));
        std::error_code e;
        if (lower(spelled).ends_with(kProjectExtension) || given.has_parent_path() || given.is_absolute()) {
            fs::path p = normalized(base / given);
            if (fs::is_directory(p, e)) p /= from_utf8(to_utf8(p.filename()) + std::string(kProjectExtension));
            if (!lower(to_utf8(p)).ends_with(kProjectExtension)) throw Refusal("not_a_project: " + to_utf8(p) + " is not an .omp file");
            if (!fs::is_regular_file(p, e)) throw Refusal("no_such_project: " + to_utf8(p));
            return p;
        }
        for (const auto& all : main_.run([&] { return std::array{desk_.recent(), desk_.in_folder()}; })) {
            for (const auto& p : all) {
                if (lower(p.name) == lower(spelled) && fs::is_regular_file(p.path, e)) return p.path;
            }
        }
        for (fs::directory_iterator at(base, e), end; !e && at != end; at.increment(e)) {
            const std::string name = lower(safe_name(spelled));
            std::error_code inner;
            if (lower(to_utf8(at->path().filename())) != name) continue;
            for (fs::directory_iterator f(at->path(), inner), none; !inner && f != none; f.increment(inner)) {
                if (lower(to_utf8(f->path().filename())) == name + std::string(kProjectExtension)) return f->path();
            }
        }
        throw Refusal("no_such_project: no recent or projects-folder project named '" + spelled + "' — project_list shows them, or pass an .omp path");
    }

    MainThread& main_;
    ProjectDesk& desk_;
    ApprovalGate* gate_;
};

}  // namespace

ToolGroup project_tools(const Services& s) {
    ToolGroup g = contract_group("core.projects");
    const Projects p(s);
    g.handle("project_info", [p](const Value&) { return p.info(); });
    g.handle("project_list", [p](const Value&) { return p.list(); });
    g.handle("project_create", [p](const Value& a) { return p.create(a); });
    g.handle("project_open", [p](const Value& a) { return p.open(a); });
    return g;
}

}  // namespace mason::editor::agent
