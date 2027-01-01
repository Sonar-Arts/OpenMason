#include "uidoc/archive_commands.hpp"

#include "core/files.hpp"
#include "core/log.hpp"
#include "plugin/host.hpp"
#include "uidoc/game_ui.hpp"
#include "uidoc/ui_document.hpp"

#include "assets.hpp"
#include "omui.hpp"
#include "packer.hpp"
#include "sbui.hpp"

#include <algorithm>
#include <ostream>

namespace mason::editor::uidoc {

namespace {

constexpr const char* kUsage = R"(usage: openmason <command>
  validate <file.omui|file.sbui>
  pack     <dir> <out-file>
  unpack   <file> <dir> [--replace]
  upgrade  <in.omui> [<out.omui>]
  export   <in.omui> <out.sbui> [--asset-id <id>]
  import   <in.sbui> <out.omui> [--portable]
)";

using Arguments = std::span<const std::string>;  // after the command

struct Usage {};
void expect(bool fits) {
    if (!fits) throw Usage();
}

// Without the separators that say nothing.
fs::path path_of(const std::string& argument) {
    fs::path out;
    for (const fs::path& part : from_utf8(argument)) if (!part.empty()) out /= part;
    return out;
}

std::string load(const fs::path& file) {
    if (!fs::exists(file)) throw author::IoFailure(to_utf8(file));
    if (fs::is_directory(file)) throw author::IoFailure("Is a directory");
    auto bytes = read_file(file);
    if (!bytes) throw author::IoFailure("Cannot read " + to_utf8(file));
    return *std::move(bytes);
}

// The same, unless it is larger than an archive may be. `too_large`: what is said then, with "%" for its size.
std::string load_archive(const fs::path& file, std::string too_large) {
    if (fs::is_regular_file(file) && fs::file_size(file) > static_cast<std::uintmax_t>(author::Limits().total_bytes)) {
        if (const auto at = too_large.find('%'); at != std::string::npos) too_large.replace(at, 1, std::to_string(fs::file_size(file)));
        ui::Findings d;
        d.error("LIMIT_EXCEEDED", "", "", std::move(too_large));
        throw ui::FormatError("Cannot read " + to_utf8(file), d);
    }
    return load(file);
}

// Warnings and errors, a line each.
void print(const ui::Findings& findings, std::ostream& out) {
    for (const ui::Finding& f : findings.list) {
        if (f.severity == ui::Finding::Severity::kInfo) continue;
        out << (f.is_error() ? "  ERROR " : "  WARNING ") << f.code;
        if (!f.entry.empty()) out << ' ' << f.entry << (f.pointer.empty() ? "" : "#" + f.pointer);
        out << ": " << f.message << '\n';
    }
}

void validate(Arguments a, std::ostream& out) {
    expect(a.size() == 1);
    const fs::path file = path_of(a[0]);
    const std::string bytes = load(file);
    ui::Findings opening;
    const bool omui = author::archive_kind(author::read_zip(bytes, {}, opening, "Cannot open archive")) == author::ArchiveKind::kOmui;
    const ui::Findings findings = omui ? author::read_omui(bytes).findings : author::read_sbui(bytes, {}).findings;
    out << "valid " << to_utf8(file) << '\n';
    print(findings, out);
}

void pack(Arguments a, std::ostream& out) {
    expect(a.size() == 2);
    author::write_file(path_of(a[1]), author::pack(path_of(a[0])));
    out << "packed " << a[1] << '\n';
}

void unpack(Arguments a, std::ostream& out) {
    expect(a.size() == 2 || (a.size() == 3 && a[2] == "--replace"));
    author::unpack(load(path_of(a[0])), path_of(a[1]), a.size() == 3);
    out << "unpacked into " << a[1] << '\n';
}

// "<name>.v0.1.bak" beside it; an older backup is never replaced.
fs::path free_backup(const fs::path& file, const author::Version& from) {
    fs::path base = file;
    base += ".v" + from.text() + ".bak";
    fs::path out = base;
    for (int n = 1; fs::exists(fs::symlink_status(out)); n++) (out = base) += "." + std::to_string(n);
    return out;
}

void upgrade(Arguments a, std::ostream& out) {
    expect(a.size() == 1 || a.size() == 2);
    const fs::path source = path_of(a[0]), target = path_of(a.back());
    const std::string original = load(source);
    const author::Upgraded up = author::upgrade_omui(original);
    if (up.stages.empty()) {
        out << "already current\n";
    } else {
        const std::string bytes = author::write_omui(up.archive);
        if (fs::exists(target) && fs::equivalent(source, target)) author::write_file(free_backup(source, up.from), original);
        author::write_file(target, bytes);
        out << "upgraded " << up.from.text() << " via [";
        for (std::size_t i = 0; i < up.stages.size(); i++) out << (i == 0 ? "" : ", ") << up.stages[i];
        out << "]\n";
    }
    print(up.findings, out);
}

void export_shared(Arguments a, std::ostream& out) {
    expect(a.size() == 2 || (a.size() == 4 && a[2] == "--asset-id"));
    author::ExportOptions options;
    if (a.size() == 4) options.asset_id = a[3];
    const author::Exported done = author::export_sbui(author::read_omui(load_archive(path_of(a[0]), "Archive is % bytes")).archive, options);
    author::write_file(path_of(a[1]), author::write_sbui(done.archive));
    out << "exported " << a[1] << '\n';
    print(done.findings, out);
}

void import_document(Arguments a, std::ostream& out) {
    expect(a.size() == 2 || (a.size() == 3 && a[2] == "--portable"));
    author::SbuiOptions options;
    options.reject_stale = false;  // it is built again from its source
    const author::SbuiArchive sbui = author::read_sbui(load_archive(path_of(a[0]), "Archive is too large"), options).archive;
    const author::Imported done = a.size() == 3 ? author::import_portable(sbui) : author::import_editable(sbui);
    author::write_file(path_of(lower(a[1]).ends_with(".omui") ? a[1] : a[1] + ".omui"), author::write_omui(done.document));
    out << "imported " << a[1] << '\n';
}

using Command = void (*)(Arguments, std::ostream&);
Command command(const std::string& name) {
    static constexpr std::pair<std::string_view, Command> kCommands[] = {
        {"validate", validate}, {"pack", pack}, {"unpack", unpack}, {"upgrade", upgrade}, {"export", export_shared}, {"import", import_document}};
    const auto it = std::ranges::find(kCommands, name, &std::pair<std::string_view, Command>::first);
    return it == std::end(kCommands) ? nullptr : it->second;
}

bool has_unknown_widget(const ui::Findings& findings) {
    return std::ranges::any_of(findings.list, [](const ui::Finding& f) { return f.code == "UNSUPPORTED_WIDGET_VERSION"; });
}

// The widgets of the installed plugins become known, as when the editor starts. What is wrong with a plugin is only told.
void learn_widgets(const Plugins& plugins) {
    Log::instance().print_from(Level::warning);
    Contributions known;
    known.add_core_file_types();
    GameTargets targets(known.targets);
    PluginHost host(known, targets, plugins.settings);
    try {
        host.load(plugins.folders);
        GameWidgets::of(known).publish();
    } catch (const std::exception& e) {
        log_warning("The widgets of the plugins are left out: {}", e.what());
    }
    Log::instance().print_from(Level::info);
}

}  // namespace

bool wants_archives(std::span<const std::string> arguments) { return !arguments.empty() && command(arguments[0]) != nullptr; }

int run_archives(std::span<const std::string> arguments, const Plugins& plugins, std::ostream& out, std::ostream& err) {
    try {
        expect(wants_archives(arguments));
        const auto run = [&] { command(arguments[0])(arguments.subspan(1), out); };
        try {
            run();
        } catch (const ui::FormatError& e) {  // nothing was written or said before
            if (!has_unknown_widget(e.findings)) throw;
            learn_widgets(plugins);
            run();
        }
        return 0;
    } catch (const Usage&) {
        err << kUsage;
        return 2;
    } catch (const ui::FormatError& e) {
        const std::string all = reason(e);
        err << all.substr(0, all.find_first_of("\r\n")) << '\n';
        print(e.findings, err);
    } catch (const std::exception& e) {
        err << "I/O error: " << e.what() << '\n';
    }
    return 1;
}

}  // namespace mason::editor::uidoc
