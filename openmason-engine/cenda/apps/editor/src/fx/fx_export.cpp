#include "fx/fx_export.hpp"

#include "fx/fx_container.hpp"
#include "fx/fx_document.hpp"
#include "fx/sprite_files.hpp"
#include "model/handle.hpp"
#include "omformat/omfx_wire.hpp"

#include "mason/particles.h"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace mason::editor::fx {

namespace {

omfx::Bytes bytes_of(std::string_view text) {
    const auto* from = reinterpret_cast<const std::byte*>(text.data());
    return {from, from + text.size()};
}
std::string text_of(const omfx::Bytes& bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

std::string joined(const std::vector<std::string>& all, const char* between) {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : between) + s;
    return out;
}

// Into a runtime of its own, as a game does it.
void compile(const omfx::Document& d) {
    const auto check = [](int status) {
        if (status < 0) throw std::runtime_error(mfx_last_error());
        return status;
    };
    const auto wire_of = [](const omfx::Bytes& b) { return reinterpret_cast<const std::uint8_t*>(b.data()); };
    const Handle<mfx_system, mfx_system_destroy> particles(mfx_system_create(64, 0));
    if (!particles) throw std::runtime_error(mfx_last_error());
    const Handle<mfx_world, mfx_world_destroy> world(mfx_world_create(particles.get(), 1));
    if (!world) throw std::runtime_error(mfx_last_error());
    std::map<std::string, int> ids;
    for (const omfx::Effect& e : d.effects) {
        std::vector<int> spawned;
        for (const omfx::SubEmitter& s : e.sub_emitters) spawned.push_back(s.effect == e.name ? -1 : ids.at(s.effect));
        const omfx::Bytes wire = omfx::encode(e);
        ids[e.name] = check(mfx_system_compile(particles.get(), wire_of(wire), static_cast<std::int64_t>(wire.size()), spawned.data(), static_cast<int>(spawned.size())));
    }
    std::vector<int> played;
    for (const omfx::Emitter& e : d.system.emitters) played.push_back(ids.at(e.effect));
    const omfx::Bytes wire = omfx::encode(d.system);
    check(mfx_world_compile(world.get(), wire_of(wire), static_cast<std::int64_t>(wire.size()), played.data(), static_cast<int>(played.size())));
}

// The key of an extension in a pointer like "/extensions/mygame:fx".
std::string key_of(const std::string& pointer) {
    std::string out;
    for (std::size_t i = pointer.find('/', 1) + 1; i < pointer.size(); ++i) {
        const bool escape = pointer[i] == '~' && i + 1 < pointer.size();
        out += escape ? (pointer[++i] == '1' ? '/' : '~') : pointer[i];
    }
    return out;
}

}  // namespace

ExportSource export_source(omfx::Document d, const fs::path& folder) {
    ExportSource out;
    for (const std::string& name : external_textures(d)) {
        const fs::path file = sprite_file(name, folder);
        std::error_code ec;
        const auto content = !file.empty() && fs::is_regular_file(file, ec) ? read_file(file) : std::nullopt;
        try {
            if (!content) throw std::runtime_error("cannot be read");
            omfx::EmbeddedSprite sprite{name, bytes_of(*content)};
            omfx::validate(sprite);
            omfx::decode_sprite(sprite);
            d.sprites.push_back(std::move(sprite));
        } catch (const std::exception&) {
            out.missing.push_back(name);
        }
    }
    out.document = std::move(d);
    return out;
}

void check_export(const omfx::Document& d) {
    try {
        compile(d);
    } catch (const std::exception& e) {
        throw std::runtime_error(d.system.name + " does not compile: " + e.what());
    }
    for (const omfx::EmbeddedSprite& s : d.sprites) {
        try {
            omfx::decode_sprite(s);
        } catch (const std::exception& e) {
            throw std::runtime_error(d.system.name + ": sprite '" + s.name + "' cannot be decoded: " + e.what());
        }
    }
}

std::string export_file_name(const ExportFormat& format, const std::string& id) {
    std::string stem;
    for (const char c : id) {
        const auto u = static_cast<unsigned char>(c);
        if ((u & 0xC0U) == 0x80U) continue;  // one '_' for each character, not for each of its bytes
        const bool stays = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        stem += stays ? c : '_';
    }
    stem.erase(0, std::min(stem.find_first_not_of('.'), stem.size()));
    if (stem.empty()) stem = format.container ? "fx" : "particles";
    if (lower(stem).ends_with(format.extension)) return stem;
    if (const std::size_t dot = stem.rfind('.'); dot != std::string::npos && dot > 0) {
        throw std::invalid_argument("wrong_extension: " + stem + " must end in " + format.extension + " for a " + format.extension.substr(1) + " write");
    }
    return stem + format.extension;
}

// --- The formats ---

std::vector<ExportFormat> FxExporter::formats() const {
    std::vector<ExportFormat> out{{"openmason.omfx", "Open Mason FX (.omfx v2)", "Particle Library", std::string(FxDocument::kExtension), std::nullopt}};
    for (const FxContainer* c : known_.fx_containers.all()) out.push_back({c->id, c->title, c->name, c->extension, *c});
    return out;
}

FxExporter::Plan FxExporter::plan(const ExportFormat& format, const omfx::Document& d) const {
    check_export(d);
    Plan out{format, export_file_name(format, d.system.name), {}, {}};
    if (!format.container) {
        out.bytes = text_of(omfx::write(d));
        return out;
    }
    const FxContainer& c = *format.container;
    if (c.self_contained) {
        for (const std::string& name : external_textures(d)) {
            out.problems.push_back("sprite '" + name + "' is not embedded: an " + c.extension + " is self-contained, embed the image (FX Sprites panel) before exporting");
        }
    }
    const GameTarget* const target = c.target.empty() ? targets_.active() : known_.targets.find(c.target);
    const std::string name_space = target ? target->name_space : c.target;
    const bool named = std::ranges::any_of(c.manifest, [](const auto& f) { return f.second.string() && *f.second.string() == "$objectId"; });
    if (named) {
        try {
            object_id(d.system.name, name_space);
        } catch (const std::invalid_argument& e) {
            out.problems.push_back(e.what());
        }
    }
    if (!out.ok()) return out;
    try {
        out.bytes = text_of(write_container(c, d, name_space));
    } catch (const std::exception& e) {
        throw std::runtime_error(format.title + " failed on " + d.system.name + ": " + e.what());
    }
    return out;
}

FxExporter::Deployment FxExporter::deployment(const ExportFormat& format) const {
    if (!format.deploys()) return {false, {}, format.title + " is an export format (saves to the project folder), not a game deploy"};
    const FxContainer& c = *format.container;
    const GameTarget* const active = targets_.active();
    if (!c.target.empty() && (!active || active->id != c.target)) {
        return {false, {}, format.title + " belongs to game target '" + c.target + "'" +
                               (active ? " (the project targets '" + active->id + "')" : " (the project has no game target)")};
    }
    const fs::path tree = active && active->writable ? targets_.place(*active).tree : fs::path();
    if (tree.empty()) return {false, {}, "the game target's resource folder is not available or not writable"};
    const std::string folder = active->folder(c.folder);  // a key it does not have: the resources themselves
    return {true, normalized(folder.empty() ? tree : tree / from_utf8(folder)), {}};
}

namespace {
void require_ok(const FxExporter::Plan& plan) {
    if (!plan.ok()) throw std::runtime_error("not exported: " + joined(plan.problems, "; "));
}
}  // namespace

void FxExporter::write(const Plan& plan, const fs::path& file) {
    require_ok(plan);
    std::string error;
    if (!write_file(file, plan.bytes, &error)) throw std::runtime_error(error);
}

FxExporter::Deployed FxExporter::deploy(const Plan& plan, bool over) const {
    require_ok(plan);
    const Deployment d = deployment(plan.format);
    if (!d.possible) throw std::runtime_error("cannot deploy: " + d.reason);
    const fs::path file = d.folder / from_utf8(plan.file_name);
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) {
        if (read_file(file) == plan.bytes) return {file, false, false};
        if (!over) return {file, false, true};
    }
    write(plan, file);
    return {file, true, false};
}

// --- The window's state ---

void FxExport::open(omfx::Document document, std::vector<std::string> notes) {
    source_ = std::move(document);
    notes_ = std::move(notes);
    report({}, false);
    conflict_.reset();
    sections_.clear();
    for (const AssetSection* s : known_.asset_sections.all()) {
        if (s->file_type != "omfx") continue;
        Section made{s->id, s->title, key_of(s->pointers.front()), s->order, s->schema, s->schema.defaults(), false};
        for (const std::string& pointer : s->pointers) {
            const auto it = std::ranges::find(source_->extensions, key_of(pointer), &std::pair<std::string, std::string>::first);
            if (it == source_->extensions.end()) continue;
            made.key = it->first;
            made.value = parse_json(it->second).value_or(Value());
            made.there = true;
            break;
        }
        sections_.push_back(std::move(made));
    }
    std::ranges::stable_sort(sections_, {}, &Section::order);
    const auto all = formats();
    if (static_cast<std::size_t>(selected_) >= all.size()) selected_ = 0;
    const auto deployable = std::ranges::find_if(all, [this](const ExportFormat& f) { return exporter_.deployment(f).possible; });
    if (deployable != all.end()) selected_ = static_cast<int>(deployable - all.begin());
}

void FxExport::close() {
    source_.reset();
    conflict_.reset();
    sections_.clear();
}

std::optional<ExportFormat> FxExport::format() const {
    const auto all = formats();
    return all.empty() ? std::nullopt : std::optional(all[std::min(static_cast<std::size_t>(selected_), all.size() - 1)]);
}

void FxExport::select(int index) {
    if (index == selected_ || index < 0) return;
    selected_ = index;
    message_.clear();
    conflict_.reset();
}

std::string FxExport::file_name() const {
    const auto f = format();
    return f && source_ ? export_file_name(*f, id()) : "";
}

FxExporter::Deployment FxExport::deployment() const {
    const auto f = format();
    return f ? exporter_.deployment(*f) : FxExporter::Deployment{false, {}, "no export target is registered"};
}

omfx::Document FxExport::document() const {
    omfx::Document out = *source_;
    for (const Section& s : sections_) {
        if (!s.there) continue;
        const auto it = std::ranges::find(out.extensions, s.key, &std::pair<std::string, std::string>::first);
        if (it == out.extensions.end()) out.extensions.emplace_back(s.key, write_json(s.value));
        else if (parse_json(it->second) != s.value) it->second = write_json(s.value);  // what nobody changed keeps its text
    }
    return out;
}

std::optional<FxExporter::Plan> FxExport::plan_or_report() {
    const auto f = format();
    if (!f || !source_) return report("Nothing to export", true), std::nullopt;
    for (const Section& s : sections_) {
        if (!s.there) continue;
        if (const auto wrong = s.schema.check(s.value); !wrong.empty()) return report(s.title + ": " + wrong.front(), true), std::nullopt;
    }
    try {
        FxExporter::Plan plan = exporter_.plan(*f, document());
        if (plan.ok()) return plan;
        report(f->title + " cannot carry this system: " + joined(plan.problems, "; "), true);
    } catch (const std::exception& e) {
        report(std::string("Export failed: ") + e.what(), true);
    }
    return std::nullopt;
}

void FxExport::export_to(const fs::path& file) {
    const auto plan = plan_or_report();
    if (!plan) return;
    try {
        FxExporter::write(*plan, file);
        report("Exported " + id() + " to " + to_utf8(file), false);
    } catch (const std::exception& e) {
        report(std::string("Export failed: ") + e.what(), true);
    }
}

void FxExport::deploy() {
    if (auto plan = plan_or_report()) deploy(std::move(*plan), false);
}

void FxExport::deploy(FxExporter::Plan plan, bool over) {
    try {
        const FxExporter::Deployed d = exporter_.deploy(plan, over);
        if (d.conflict) {
            conflict_ = std::move(plan);
            conflict_file_ = d.file;
            report({}, false);
        } else if (!d.written) {
            report("Already deployed: " + to_utf8(d.file) + " is up to date", false);
        } else {
            report("Deployed " + id() + " to " + to_utf8(d.file), false);
        }
    } catch (const std::exception& e) {
        report(std::string("Deploy failed: ") + e.what(), true);
    }
}

void FxExport::resolve_conflict(bool replace) {
    auto plan = std::exchange(conflict_, std::nullopt);
    if (!plan) return;
    if (replace) deploy(std::move(*plan), true);
    else report("Not deployed: kept the game's " + to_utf8(conflict_file_.filename()), false);
}

void FxExport::report(std::string text, bool error) {
    message_ = std::move(text);
    failed_ = error;
}

}  // namespace mason::editor::fx
