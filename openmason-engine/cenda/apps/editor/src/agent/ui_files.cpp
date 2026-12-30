#include "agent/ui_access.hpp"

#include <algorithm>

namespace mason::editor::agent {

using uidoc::Documents;
using uidoc::UiDocument;
using uidoc::UiDocumentPtr;

namespace {

bool collect_all(const Value& args) {
    const std::string mode = lower(text_of(args, "mode").value_or("shared"));
    if (mode == "shared") return false;
    if (mode == "collect_all" || mode == "collect-all") return true;
    static const std::vector<std::string> kModes{"shared", "collect_all"};
    throw invalid_choice("mode", *text_of(args, "mode"), kModes);
}

std::string last_part(const std::string& id) { return id.substr(id.rfind('/') + 1); }  // npos + 1 is 0

Value checked(const uidoc::HostCheck& c) {
    Fields out;
    out.add("gameWouldOpen", c.runnable());
    std::vector<std::string> lines = c.lines();
    if (lines.size() > 30) lines.resize(30);
    if (!lines.empty()) out.add("findings", texts_value(lines));
    return out;
}

// "a/b.report.json" for "a/b.sbui".
fs::path report_of(const fs::path& sbui) {
    fs::path out = sbui;
    out.replace_extension();
    return out += ".report.json";
}

// What a file or an export is refused for, all of it.
template <typename F>
auto explained(F&& what) {
    try {
        return what();
    } catch (const mason::ui::FormatError& e) {
        throw Refusal(uidoc::reason(e));
    }
}

bool is_there(const uidoc::Deploy::File& f) { return !f.conflict && read_file(f.target) == f.bytes.text(); }

}  // namespace

// --- Saving ---

Reply UiFiles::save(const Value& args) const { return save(text_of(args, "doc").value_or(""), std::nullopt, false, false); }

Reply UiFiles::save_as(const Value& args) const {
    const auto path = text_of(args, "path");
    const bool prompt = flag_or(args, "prompt", false);
    if (!path && !prompt) throw Refusal("ui_save_as needs path (e.g. project:UI/menus/pause_v2) or prompt:true; ui_save saves to the document's own file");
    return save(text_of(args, "doc").value_or(""), path, prompt, flag_or(args, "overwrite", false));
}

// Whatever lies there goes through the policy, also what is open.
bool UiFiles::in_game(const fs::path& file) const {
    try {
        return ui_.files.sandbox().check(core_write_kind("omui"), normalized(file)).root == WriteRoot::target;
    } catch (const Refusal&) {
        return false;  // somebody opened it from elsewhere: their own
    }
}

Reply UiFiles::save(const std::string& doc, const std::optional<std::string>& path, bool prompt, bool overwrite) const {
    struct {
        UiDocumentPtr document;
        fs::path file, place;
        std::string title, stem;
    } t;
    ui_.main.run([&] {
        t.document = ui_.document(doc);
        ui_.require_savable(*t.document);
        if (!ui_.desk().complete(*t.document)) throw Refusal(t.document->message);
        t.file = t.document->path(), t.place = ui_.documents().default_target(*t.document);
        t.title = t.document->title(), t.stem = last_part(t.document->id());
    });
    const bool own = !path && !prompt && !t.file.empty();
    const auto write = [&](const fs::path& target) {
        ui_.require_savable(*t.document);
        std::string error;
        // Its own file, when somebody else changed that meanwhile: only over it when it was said so.
        if (own && !overwrite) t.document->save(false, &error);
        else error = ui_.documents().save_as(*t.document, target);
        if (!error.empty()) throw std::runtime_error(error);
        ui_.documents().project().entries(true);  // a component can be placed at once
        ui_.desk().files_written();
        return true;
    };
    WriteRequest request{.kind = core_write_kind("omui"), .name = t.stem, .details = {"UI document " + t.title}};
    WriteOutcome outcome;
    if (own && !in_game(t.file)) {
        outcome = ui_.files.save_in_place(t.file, write);
    } else if (own) {
        request.path = to_utf8(t.file), request.overwrite = true;
        request.details.front() += " (game resources)";
        outcome = ui_.files.save(request, write);
    } else {
        request.path = path, request.prompt = prompt, request.overwrite = overwrite;
        if (!path && !prompt) {
            if (t.place.empty()) throw Refusal("No project is open, so the document has no convention path: pass path (exports:<name>.omui) or prompt:true");
            request.path = to_utf8(t.place);
        }
        outcome = ui_.files.save(request, write);
    }
    if (!outcome.ok) return outcome.value();
    return ui_.main.run([&]() -> Reply { return ui_.about(*t.document).add("saved", outcome.path).add("promptedUser", outcome.prompted.value_or(false)); });
}

// --- Exporting ---

Reply UiFiles::export_document(const Value& args) const {
    const std::string doc = text_of(args, "doc").value_or("");
    const auto path = text_of(args, "path");
    const bool prompt = flag_or(args, "prompt", false), overwrite = flag_or(args, "overwrite", false), into_game = flag_or(args, "deploy", false);
    if (into_game && path) throw Refusal("deploy writes to the game target's own layout: drop path");
    const bool all = collect_all(args);
    if (into_game) return deploy(doc, all, overwrite);

    UiDocumentPtr d;
    WriteRequest request{.kind = core_write_kind("sbui"), .path = path, .prompt = prompt, .overwrite = overwrite};
    ui_.main.run([&] {
        d = ui_.document(doc);
        if (!ui_.desk().complete(*d)) throw Refusal(d->message);
        const fs::path usual = normalized(ui_.documents().default_export_target(*d));
        if (!path && !prompt) request.path = to_utf8(usual);
        request.name = to_utf8(usual.stem());
        request.details = {"SBUI export of " + d->title() + " (" + (all ? "collect_all" : "shared") + ")", "also writes <name>.report.json beside it"};
    });
    Documents::Exported exported;
    const WriteOutcome outcome = ui_.files.save(request, [&](const fs::path& target) {
        const fs::path report = report_of(target);
        std::error_code ec;
        if (fs::is_symlink(report, ec)) throw Refusal("path_outside_sandbox: " + to_utf8(report) + " is a symbolic link");
        exported = ui_.documents().export_to(*d, target, all);
        if (!exported.error.empty()) {
            std::string why = exported.error;
            for (int left = 8; const mason::ui::Finding& f : exported.findings) {
                if (f.is_error() && left-- > 0) why += "\n- " + f.message;
            }
            throw std::runtime_error(why);
        }
        ui_.desk().files_written();
        return true;
    });
    if (!outcome.ok) return outcome.value();
    Fields out;
    out.add("ok", true).add("path", outcome.path).add("mode", all ? "collect_all" : "shared").add("report", to_utf8(report_of(from_utf8(outcome.path))));
    if (!exported.findings.empty()) {
        using Severity = mason::ui::Finding::Severity;
        Array lines;
        for (const mason::ui::Finding& f : exported.findings) {
            if (f.severity != Severity::kInfo && lines.size() < 20) lines.push_back((f.is_error() ? "error: " : "warning: ") + f.message);
        }
        out.add("diagnostics", std::move(lines));
    }
    if (exported.check) out.add("hostCheck", checked(*exported.check));
    return out.add("promptedUser", outcome.prompted.value_or(false));
}

// The document and what it needs of the project, where the game looks for them. Never one the game would refuse.
Reply UiFiles::deploy(const std::string& doc, bool all, bool overwrite) const {
    if (!ui_.main.run([&] { return ui_.documents().can_deploy(); })) {
        throw Refusal("The project has no game target that ships UI documents (File > Game Target); export without deploy instead");
    }
    const auto game = ui_.files.sandbox().path(WriteRoot::target);
    if (!game) throw Refusal("The game target's resource folder is not available to the tool");
    const uidoc::Deploy plan = ui_.main.run([&] {
        const UiDocumentPtr d = ui_.document(doc);
        if (!ui_.desk().complete(*d)) throw Refusal(d->message);
        return explained([&] { return ui_.documents().plan_deploy(*d, all, *game); });
    });
    const auto inside = [&](const fs::path& file) { return with_slashes(normalized(file).lexically_relative(normalized(*game))); };
    Fields out;
    out.add("screen", plan.screen).add("hostCheck", checked(plan.check));
    if (!plan.check.runnable()) {
        return out.add("ok", false).add("reason", "the game would refuse this screen: fix hostCheck.findings first (nothing written)");
    }
    if (const auto conflicts = plan.conflicts(); !conflicts.empty() && !overwrite) {
        Array files;
        for (const uidoc::Deploy::File& f : conflicts) files.push_back(inside(f.target));
        return out.add("ok", false)
            .add("reason", "these game files exist with different content; pass overwrite:true to replace them (nothing written)")
            .add("conflicts", std::move(files));
    }
    if (std::ranges::all_of(plan.files, is_there)) {  // the project is the game's own folder: the check was all there is to do
        out.add("ok", true).add("inPlace", true).add("written", Array{});
        if (!plan.notes.empty()) out.add("notes", texts_value(plan.notes));
        return out.add("promptedUser", false);
    }
    const fs::path first = normalized(plan.files.front().target);
    WriteRequest request{.kind = core_write_kind("omui"), .path = "target:" + inside(first), .overwrite = overwrite || plan.files.front().conflict, .name = plan.screen};
    request.details.push_back("Deploy UI screen '" + plan.screen + "' into the game's UI content (" + std::to_string(plan.files.size()) + " file(s))");
    for (const uidoc::Deploy::File& f : plan.files) request.details.push_back((f.conflict ? "replace " : "write ") + inside(f.target));
    Array written;
    const WriteOutcome outcome = ui_.files.save(request, [&](const fs::path& target) {
        if (WriteSandbox::canonical(target) != WriteSandbox::canonical(first)) throw Refusal("deploy only writes the game's own layout (" + inside(first) + ")");
        for (const fs::path& f : uidoc::write_deploy(plan, overwrite)) written.push_back(inside(f));
        return true;
    });
    if (!outcome.ok) return outcome.value();
    out.add("ok", true).add("written", std::move(written));
    if (!plan.notes.empty()) out.add("notes", texts_value(plan.notes));
    return out.add("promptedUser", outcome.prompted.value_or(false));
}

// --- Importing ---

Reply UiFiles::import_sbui(const Value& args) const {
    const fs::path file = ui_.files.sandbox().existing(need_text(args, "path"));
    const fs::path target = ui_.main.run([&] { return explained([&] { return ui_.documents().import_target(file); }); });
    if (target.empty()) throw Refusal("Importing writes into the project: open a project first");
    UiDocumentPtr opened;
    // Its assets are written with it: nothing is, before it may be.
    const WriteOutcome outcome = ui_.files.save({.kind = core_write_kind("omui"), .path = to_utf8(target), .name = to_utf8(target.stem()),
                                                 .details = {"Import of " + to_utf8(file.filename()) + " (its collected assets become project assets)"}},
                                                [&](const fs::path& approved) {
                                                    const Documents::Opened o = ui_.documents().import_into_project(file, approved);
                                                    ui_.documents().project().entries(true);
                                                    ui_.desk().files_written();
                                                    if (!o.document) throw std::runtime_error(o.error);
                                                    opened = o.document;
                                                    ui_.desk().show();
                                                    return true;
                                                });
    if (!outcome.ok) return outcome.value();
    return ui_.main.run([&]() -> Reply { return ui_.about(*opened); });
}

}  // namespace mason::editor::agent
