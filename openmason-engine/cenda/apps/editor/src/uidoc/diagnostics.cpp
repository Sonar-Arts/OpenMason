#include "uidoc/diagnostics.hpp"

#include "export_plan.hpp"
#include "references.hpp"
#include "script_check.hpp"
#include "uidoc/screen.hpp"
#include "validate.hpp"

#include <charconv>

namespace mason::editor::uidoc {

namespace {

using Source = Trouble::Source;

// The severities of all of them are in the same order.
template <typename S>
Trouble::Severity severity(S s) { return static_cast<Trouble::Severity>(s); }

}  // namespace

const std::vector<Trouble>& Diagnostics::of(const ArchivePtr& doc, const Running* running) {
    const std::uint64_t instance = running != nullptr ? running->instance : 0;
    if (doc == known_for_ && instance == instance_) return known_;
    std::vector<Trouble> out;

    ui::Findings format;
    author::validate(*doc, format);
    for (const ui::Finding& f : format.list) {
        if (f.severity != ui::Finding::Severity::kInfo) out.push_back({severity(f.severity), Source::format, element_at(*doc, f.pointer), f.message, f.entry + f.pointer});
    }
    try {
        const author::Sources sources = project_.sources();
        const author::Resolution r = author::Resolver(*doc, sources).resolve_all();
        const auto add = [&](const ui::Findings& all) {
            for (const ui::Finding& f : all.list) {
                if (f.severity != ui::Finding::Severity::kInfo) out.push_back({severity(f.severity), Source::assets, "", f.message, f.entry + f.pointer});
            }
        };
        add(r.findings);
        add(author::check_sprite_use(*doc, r, texture_sizes(project_.game().textures)));
    } catch (const std::exception& e) {
        out.push_back({Trouble::Severity::warning, Source::assets, "", "Dependency check failed: " + reason(e), ""});
    }
    if (running != nullptr) {
        for (const ui::Diagnostic& d : running->diagnostics) out.push_back({severity(d.severity), Source::runtime, d.element, d.message, d.code});
        if (running->has_element) {
            for (const ui::Diagnostic& d : author::unresolved(*doc, running->has_element)) out.push_back({severity(d.severity), Source::references, d.element, d.message, d.code});
        }
    }
    for (const auto& [id, source] : doc->scripts) {
        for (const ui::ScriptDiagnostic& found : author::check_script(source, id + ".lua")) {
            const ScriptDiagnostic d = ScriptDiagnostic::of(found);
            out.push_back({severity(d.severity), Source::script, d.element, d.headline(), d.location(), d.line, id});
        }
    }
    known_for_ = doc;
    instance_ = instance;
    known_ = std::move(out);
    return known_;
}

std::string element_at(const author::Archive& doc, std::string_view pointer) {
    if (!pointer.starts_with("/root")) return {};
    const ui::Node* n = doc.document.root.get();
    const std::size_t first = pointer.find('/', 1);
    pointer = first == std::string_view::npos ? std::string_view() : pointer.substr(first);
    constexpr std::string_view kChildren = "/children/";
    while (pointer.starts_with(kChildren)) {
        pointer.remove_prefix(kChildren.size());
        std::size_t index = 0;
        const auto r = std::from_chars(pointer.data(), pointer.data() + pointer.size(), index);
        const std::size_t end = static_cast<std::size_t>(r.ptr - pointer.data());
        if (r.ec != std::errc{} || (end < pointer.size() && pointer[end] != '/') || index >= n->children.size()) break;
        n = n->children[index].get();
        pointer.remove_prefix(end);
    }
    return n->id;
}

}  // namespace mason::editor::uidoc
