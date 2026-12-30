#include "app/uidoc/shared.hpp"

#include "core/files.hpp"
#include "uidoc/node_commands.hpp"
#include "uidoc/override_commands.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <format>

namespace mason::editor::uiwork {

// --- Documents ----------------------------------------------------------------------------------------------

Shared::Shown& Shared::shown(UiDocument& d) {
    Shown& s = shown_[&d];
    if (s.stage) return s;
    for (const UiDocumentPtr& open : documents.all()) {
        if (open.get() == &d) s.document = open;
    }
    s.view = std::make_unique<DocumentView>(restore_view(d));
    s.stage = std::make_unique<Stage>(d, project, game);
    s.stage->on_files_changed = [this](const std::vector<fs::path>& files) { files_changed(files); };
    return s;
}

DocumentView* Shared::view() { return doc() != nullptr ? &view(*doc()) : nullptr; }
DocumentView& Shared::view(UiDocument& d) { return *shown(d).view; }
Stage* Shared::stage() { return doc() != nullptr ? &stage(*doc()) : nullptr; }
Stage& Shared::stage(UiDocument& d) { return *shown(d).stage; }

Screen* Shared::screen() {
    Stage* const s = stage();
    return s != nullptr ? s->screen() : nullptr;
}

Element Shared::element(std::string_view key) {
    Screen* const s = key.empty() ? nullptr : screen();
    return s != nullptr ? s->find(key) : Element();
}

const ui::Node* Shared::node(std::string_view key) const {
    const UiDocument* const d = doc();
    return d == nullptr || key.empty() || is_inner(key) ? nullptr : find(d->root(), key);
}

void Shared::note_focus() { panel_focused |= ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows); }

void Shared::begin_frame() {
    hovered = std::exchange(next_hovered_, {});
    designer_focused = panel_focused = keys_claimed = false;
    std::erase_if(shown_, [](const auto& s) { return s.second.document.expired(); });
}

// --- Assets -------------------------------------------------------------------------------------------------

void Shared::edit_texture(const std::string& ref) {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    const std::string problem = textures_.edit(editable_texture(d->archive(), ref, project), open_texture, project.game().textures);
    d->message = problem.empty() ? "Opened " + ref + " in the Texture Editor" : problem;
}

std::string Shared::edit_container(const fs::path& container) {
    return textures_.edit({to_utf8(container.stem()), container, true, {}}, open_texture, project.game().textures);
}

std::string Shared::texture_saved(const fs::path& file) {
    std::vector<fs::path> changed{file};
    std::string problem;
    try {
        changed = textures_.saved(file, project.game().textures);
    } catch (const std::exception& e) {
        problem = std::string("Texture saved, but its texture container could not be re-exported: ") + e.what();
        if (doc() != nullptr) doc()->message = problem;
    }
    files_changed(changed);
    return problem;
}

void Shared::files_changed(const std::vector<fs::path>&) {
    asset_epoch_++;
    for (auto& [d, s] : shown_) {
        if (s.stage) s.stage->assets_changed();
    }
}

void Shared::game_changed() {
    asset_epoch_++;
    for (auto& [d, s] : shown_) {
        if (s.stage) s.stage->game_changed();
    }
}

// --- Edits --------------------------------------------------------------------------------------------------

bool Shared::run(const Command& command) { return doc() != nullptr && doc()->execute(command); }

void Shared::end_interaction() {
    if (doc() != nullptr) doc()->end_interaction();
}

void Shared::undo() {
    if (doc() != nullptr) doc()->history().undo();
}

void Shared::redo() {
    if (doc() != nullptr) doc()->history().redo();
}

void Shared::select(const std::string& key, bool additive) {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    if (!key.empty() && additive) d->toggle(key);
    else if (!additive) d->select(key.empty() ? Keys() : Keys{key});
}

void Shared::select_siblings() {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    const std::string primary = d->primary();
    const std::optional<Place> at = primary.empty() || is_inner(primary) ? std::nullopt : locate(d->root(), primary);
    Keys keys;
    for (const NodePtr& n : at ? list_of(*find(d->root(), at->parent), at->slot) : d->root().children) keys.push_back(n->id);
    d->select(keys.empty() ? Keys{d->root().id} : keys);
}

void Shared::select_parent() {
    UiDocument* const d = doc();
    const std::string primary = d != nullptr ? d->primary() : "";
    if (primary.empty()) return;
    if (const std::size_t slash = primary.rfind('/'); slash != std::string::npos) return d->select({primary.substr(0, slash)});
    if (const std::optional<Place> at = locate(d->root(), primary)) d->select({at->parent});
}

Place Shared::insertion_point() const {
    const UiDocument& d = *doc();
    const Place end{d.root().id, "", kLast};
    const std::string primary = d.primary();
    if (primary.empty() || is_inner(primary)) return end;
    if (const ui::Node* const n = find(d.root(), primary); n != nullptr && accepts_children(n->type)) return {n->id, "", kLast};
    const std::optional<Place> at = locate(d.root(), primary);
    return at ? Place{at->parent, at->slot, at->index + 1} : end;
}

void Shared::delete_selection() {
    UiDocument* const d = doc();
    if (d == nullptr || d->selection().empty()) return;
    if (!document_nodes(d->selection()).empty()) {
        run(delete_nodes(d->selection()));
        return;
    }
    std::vector<Command> resets;
    for (const std::string& key : d->selection()) resets.push_back(reset_override(key));
    run(compound("Reset overrides", std::move(resets)));
}

void Shared::duplicate_selection() {
    if (doc() != nullptr) run(duplicate(doc()->selection()));
}

void Shared::copy_selection() {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    std::optional<author::Archive> payload = copy_elements(d->archive(), d->selection());
    if (!payload) {
        d->message = "Select elements to copy (component internals cannot be copied)";
        return;
    }
    if (const std::string text = to_text(*payload); !text.empty()) ImGui::SetClipboardText(text.c_str());
    const std::size_t n = payload->document.root->children.size();
    copied_ = std::move(payload);
    d->message = "Copied " + std::to_string(n) + (n == 1 ? " element" : " elements");
}

void Shared::cut_selection() {
    if (doc() == nullptr) return;
    copy_selection();
    if (copied_) run(delete_nodes(doc()->selection()));
}

namespace {
std::optional<author::Archive> on_clipboard() {
    const char* const text = ImGui::GetClipboardText();
    return text == nullptr ? std::nullopt : elements_from_text(text);
}
}  // namespace

bool Shared::can_paste() const { return copied_ || on_clipboard(); }

void Shared::paste() {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    std::optional<author::Archive> payload = on_clipboard();
    if (!payload) payload = copied_;
    if (payload) run(uidoc::paste(std::move(*payload), insertion_point()));
    else d->message = "Nothing to paste";
}

void Shared::add(const std::string& type) {
    if (doc() != nullptr) run(create_node(type, insertion_point()));
}

void Shared::wrap_selection(const std::string& type) {
    if (doc() != nullptr) run(wrap(doc()->selection(), type));
}

void Shared::reorder_selection(int by) {
    if (doc() == nullptr) return;
    std::vector<Command> steps;
    for (const std::string& id : document_nodes(doc()->selection())) steps.push_back(by == kToFront || by == kToBack ? reorder_to_end(id, by == kToFront) : reorder(id, by));
    if (steps.empty()) return;
    run(steps.size() == 1 ? steps.front() : compound("Reorder", steps));
}

// --- Elements with a position of their own --------------------------------------------------------------------

namespace {

const ui::Value* style_value(const ui::ComputedStyle& style, std::string_view property) { return style.get(property); }

double style_number(const ui::ComputedStyle& style, std::string_view property) {
    const ui::Value* const v = style_value(style, property);
    return v != nullptr && v->number() != nullptr ? *v->number() : 0;
}

ui::Value rounded(float v) { return ui::Value(static_cast<double>(std::floor(v + 0.5f))); }

}  // namespace

bool Shared::is_absolute(std::string_view key) {
    const Element el = element(key);
    if (!el) return false;
    const ui::ComputedStyle style = el.style();
    const ui::Value* const v = style_value(style, "position");
    return v != nullptr && v->string() != nullptr && *v->string() == "absolute";
}

ImVec2 Shared::offsets(std::string_view key) {
    const Element el = element(key);
    if (!el) return {0, 0};
    const float scale = view() != nullptr ? view()->scale() : 1;
    const ui::ComputedStyle style = el.style();
    const ui::Rect r = el.rect();
    const Element parent = el.parent();
    const ui::Rect p = parent ? parent.rect() : ui::Rect{};
    const ui::ComputedStyle around = parent ? parent.style() : ui::ComputedStyle{};
    const auto offset = [&](const char* property, float at, float from, const char* border) {
        const ui::Value* const v = style_value(style, property);
        return v != nullptr && v->number() != nullptr ? static_cast<float>(*v->number()) : (at - from) / scale - static_cast<float>(style_number(around, border));
    };
    return {offset("left", r.x, p.x, "border-left-width"), offset("top", r.y, p.y, "border-top-width")};
}

void Shared::nudge(int dx, int dy) {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    std::vector<Command> steps;
    for (const std::string& key : document_nodes(d->selection())) {
        if (!is_absolute(key)) continue;
        const ImVec2 at = offsets(key);
        steps.push_back(set_style({key}, {{"left", rounded(at.x + static_cast<float>(dx))}, {"top", rounded(at.y + static_cast<float>(dy))}}, "Nudge"));
    }
    if (steps.empty()) {
        d->message = "Arrow keys move absolutely positioned elements; flow elements follow their container";
        return;
    }
    Command all = compound("Nudge", std::move(steps));
    all.merge_key = "nudge:" + ui::bracketed(d->selection());
    run(all);
}

void Shared::align(Align how) {
    UiDocument* const d = doc();
    if (d == nullptr) return;
    std::vector<AlignItem> items;
    std::optional<Box> parent;
    for (const std::string& key : document_nodes(d->selection())) {
        const Element el = element(key);
        if (!el || !is_absolute(key)) continue;
        const ImVec2 at = offsets(key);
        items.push_back({key, Box::of(el.rect()), at.x, at.y});
        if (el.parent()) parent = Box::of(el.parent().rect());
    }
    if (items.empty()) {
        d->message = "Align works on absolutely positioned elements; use the container's flex controls for flow layout";
        return;
    }
    std::vector<Command> steps;
    for (const Placement& p : aligned(how, items, parent, view()->scale())) {
        steps.push_back(set_style({p.key}, {{"left", ui::Value(static_cast<double>(p.left))}, {"top", ui::Value(static_cast<double>(p.top))}}, "Align"));
    }
    if (!steps.empty()) run(compound(how == Align::distribute_x || how == Align::distribute_y ? "Distribute" : "Align", std::move(steps)));
}

bool Shared::can_align() {
    return doc() != nullptr && std::ranges::any_of(document_nodes(doc()->selection()), [&](const std::string& key) { return is_absolute(key); });
}

std::string shown_path(const Shared& s, const fs::path& file) {
    const std::string relative = s.project.relative(file);
    return relative.empty() ? to_utf8(file) : relative;
}

std::string date_and_time(std::int64_t milliseconds) {
    const auto seconds = static_cast<std::time_t>(milliseconds / 1000);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &seconds);
#else
    localtime_r(&seconds, &t);
#endif
    constexpr const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return std::format("{} {}, {}, {}:{:02} {}", months[t.tm_mon], t.tm_mday, t.tm_year + 1900, (t.tm_hour + 11) % 12 + 1, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
}

// --- Fields that are typed into ----------------------------------------------------------------------------------

bool FieldHold::begin(Shared& s) {
    front_ = s.documents.active();
    const UiDocumentPtr shown = document_.lock();
    const bool holds = in_use_ && std::ranges::contains(s.documents.all(), shown);
    if (!holds) document_ = front_;
    else if (shown != front_) s.documents.activate(shown.get());
    return !holds;
}

void FieldHold::end(Shared& s) {
    if (document_.lock() != front_) s.documents.activate(front_.get());
    front_.reset();
    in_use_ = ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
}

}  // namespace mason::editor::uiwork
