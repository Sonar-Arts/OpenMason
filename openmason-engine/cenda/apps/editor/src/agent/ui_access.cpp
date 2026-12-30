#include "agent/ui_access.hpp"

#include "agent/json_text.hpp"

namespace mason::editor::agent {

using uidoc::UiDocument;
using uidoc::UiDocumentPtr;

namespace {

std::string_view name_of(UiDocument::Origin o) {
    switch (o) {
        case UiDocument::Origin::file: return "file";
        case UiDocument::Origin::sbui_copy: return "sbui_copy";
        case UiDocument::Origin::recovered: return "recovered";
        case UiDocument::Origin::fresh: break;
    }
    return "new";
}

}  // namespace

Array texts_value(const std::vector<std::string>& all) { return {all.begin(), all.end()}; }

UiDesk& UiAccess::desk() const {
    if (!desk_) throw Refusal("The UI Editor is not available (open a project first)");
    return *desk_;
}

UiDocumentPtr UiAccess::document(const std::string& ref) const {
    if (ref.empty()) {
        if (UiDocumentPtr d = documents().active()) return d;
        throw Refusal("No UI document is open (ui_new creates one, ui_open opens a file)");
    }
    const std::vector<UiDocumentPtr> all = documents().all();
    std::vector<UiDocumentPtr> hits;
    for (const UiDocumentPtr& d : all) {
        const fs::path file = d->path();
        if (ref == d->id() || (!file.empty() && (ref == to_utf8(file.filename()) || ref == documents().project().relative(file) || ref == to_utf8(file)))) hits.push_back(d);
    }
    if (hits.empty()) {
        for (const UiDocumentPtr& d : all) {
            if (ref == d->title()) hits.push_back(d);
        }
    }
    if (hits.size() == 1) return hits.front();
    std::vector<std::string> known;
    for (const UiDocumentPtr& d : all) known.push_back(d->id());
    throw Refusal((hits.empty() ? "No open UI document '" : "Ambiguous document '") + ref + "'. Open: " + mason::ui::bracketed(known) + " (ui_documents lists them)");
}

std::string UiAccess::shown(const fs::path& file) const {
    const std::string inside = documents().project().relative(file);
    return inside.empty() ? to_utf8(normalized(file)) : inside;
}

std::optional<uidoc::Recovery::Slot> UiAccess::left_by_a_crash(const UiDocument& d) const {
    return d.path().empty() ? std::nullopt : documents().recovery().newer_than(d.path());
}

Fields UiAccess::about(UiDocument& d) const {
    Fields out;
    out.add("doc", d.id()).add("title", d.title()).add("kind", d.archive().manifest.is_component ? "component" : "screen");
    if (!d.path().empty()) out.add("file", shown(d.path()));
    out.add("origin", name_of(d.origin())).add("active", documents().active().get() == &d).add("dirty", desk().unsaved(d));
    out.unless_empty("undo", d.history().undo_label()).unless_empty("redo", d.history().redo_label()).add("selection", texts_value(d.selection()));
    if (d.path().empty()) {
        if (const fs::path place = documents().default_target(d); !place.empty()) out.add("saveTarget", shown(place));
    }
    out.unless_empty("message", d.message);
    if (left_by_a_crash(d)) {
        out.add("recovery", "a newer crash-recovery copy exists; the author must Restore or Discard it in the Designer before this document can be saved");
    }
    return out;
}

void UiAccess::require_savable(UiDocument& d) const {
    if (left_by_a_crash(d)) {
        throw Refusal("'" + d.title() + "' has a newer crash-recovery copy: saving now would bury it. The author must Restore or Discard it in the Designer first");
    }
}

uidoc::Screen* UiAccess::laid_out(UiDocument& d, bool require) const {
    uidoc::Stage& stage = desk().stage(d);
    stage.sync();
    uidoc::Screen* const screen = stage.screen();
    if (!screen) {
        if (require) throw Refusal("The document has no runtime to inspect" + (stage.error().empty() ? std::string(" (the game font failed to load)") : ": " + stage.error()));
        return nullptr;
    }
    const uidoc::DocumentView& v = desk().view(d);
    screen->set_metrics({static_cast<float>(v.frame_width), static_cast<float>(v.frame_height), v.ui_scale, v.pixel_ratio});
    screen->update();
    return screen;
}

}  // namespace mason::editor::agent
