#include "app/uidoc/ui_workspace.hpp"

#include "core/log.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <utility>

namespace mason::editor {

using namespace uiwork;

UiWorkspace::UiWorkspace(SaveFlow& saving, FileDialog& files, uidoc::StageGame brings, std::function<fs::path()> project, std::function<const uidoc::Game*()> game, fs::path recovery)
    : saving_(saving), files_(files), project_(std::move(project), std::move(game)), open_(project_, std::move(recovery)), shared_(open_, std::move(brings)),
      assets_(shared_, {.create = [this] { create(); }, .import_sbui = [this] { ask_to_import(); }, .opened = [this](const Documents::Opened& o) { opened(o); }}),
      designer_(shared_, {.create = [this](Template of) { create(of); },
                          .open = [this] { ask_to_open(); },
                          .graphs = [this] { open_graphs(); },
                          .open_file = [this](const fs::path& p) { opened(open_.open(p)); },
                          .close = [this](const std::vector<UiDocumentPtr>& which) { close(which); },
                          .errors = [this] { return diagnostics_.errors(); }}),
      dialogs_(shared_, files) {
    open_.stamps = [this](const UiDocument& d) { return view_stamps(d, shared_.view(const_cast<UiDocument&>(d))); };
    shared_.has_pending = [this](const UiDocument& d) { return script_.has_unapplied(d); };
    shared_.flush_pending = [this](UiDocument& d) {
        if (script_.has_unapplied(d)) script_.flush(d);
    };
    dialogs_.opened = [this](const Documents::Opened& o) { opened(o); };
    graphs_.jump = [this](const std::string& element) {
        if (shared_.doc() == nullptr || element.empty()) return;
        shared_.doc()->select({element});
        shared_.frame_selection = true;
    };
    graphs_.save_document = [this] {
        for (const UiDocumentPtr& d : open_.all()) {
            if (d.get() == graphs_.document()) return save(d);
        }
    };
}

// What is unsaved and was not let go stays for the next start.
UiWorkspace::~UiWorkspace() {
    for (const UiDocumentPtr& d : open_.all()) {
        if (d->unsaved()) open_.recovery().write(*d);
        else open_.recovery().clear(*d);
    }
}

// --- Commands ---

void UiWorkspace::reveal() {
    if (show) show();
    shared_.focus = DesignerPanel::kTitle;
}

fs::path UiWorkspace::folder() const {
    std::error_code ec;
    if (const fs::path ui = project_.ui_folder(); !ui.empty() && fs::is_directory(ui, ec)) return ui;
    const fs::path root = project_.root();
    return root.empty() && home ? home() : root;
}

void UiWorkspace::create(std::optional<Template> of) {
    if (of) reveal();
    dialogs_.create(of);
}

void UiWorkspace::ask_to_open() {
    files_.open_file("Open UI Document", folder(), {".omui", ".sbui"}, [this](const fs::path& p) { opened(open_.open(p)); });
}

void UiWorkspace::ask_to_import() {
    files_.open_file("Import SBUI into Project", folder(), {".sbui"}, [this](const fs::path& p) {
        opened(open_.import_into_project(p));
        project_.entries(true);
        if (on_files) on_files();
    });
}

bool UiWorkspace::complete(UiDocument& d, const char* not_done) {
    shared_.flush_pending(d);
    if (graphs_.document() != &d) return true;
    std::string why = graphs_.apply();
    if (why.empty()) return true;
    constexpr std::string_view kSame = "Not saved: ";
    if (why.starts_with(kSame)) why.erase(0, kSame.size());
    d.message = std::string(not_done) + ": its graphs: " + why;
    return false;
}

void UiWorkspace::save(const UiDocumentPtr& d) {
    if (!complete(*d, "Not saved")) return;
    // A new one goes where its id belongs, without a question, unless something lies there.
    std::error_code ec;
    if (const fs::path place = open_.default_target(*d); d->path().empty() && (place.empty() || fs::exists(place, ec))) saving_.save_as(d);
    else saving_.save({d});
}

void UiWorkspace::save_active() {
    if (const UiDocumentPtr d = open_.active()) save(d);
}

void UiWorkspace::save_active_as() {
    const UiDocumentPtr d = open_.active();
    if (d && complete(*d, "Not saved")) saving_.save_as(d);
}

void UiWorkspace::save_all() {
    const std::vector<std::string> failed = save_with_project();
    if (failed.empty() || shared_.doc() == nullptr) return;
    std::string all;
    for (const std::string& f : failed) all += (all.empty() ? "" : "; ") + f;
    shared_.doc()->message = "Not saved: " + all;
}

void UiWorkspace::export_active() {
    const UiDocumentPtr d = open_.active();
    if (!d) return;
    reveal();
    dialogs_.ask_export(d);
}

void UiWorkspace::close_active() {
    if (const UiDocumentPtr d = open_.active()) close({d});
}

void UiWorkspace::close(const std::vector<UiDocumentPtr>& which) {
    std::vector<std::shared_ptr<Savable>> all;
    for (const UiDocumentPtr& d : which) {
        if (!complete(*d, "Not closed")) return;  // the graphs would be lost without a word
        all.push_back(d);
    }
    saving_.before_closing(all, [this, which] {
        for (const UiDocumentPtr& d : which) open_.close(d.get());
    });
}

void UiWorkspace::rename_chosen() {
    if (shared_.doc() == nullptr || shared_.doc()->primary().empty()) return;
    shared_.rename = shared_.doc()->primary();
    ImGui::SetWindowFocus(HierarchyPanel::kTitle);  // now: after the field for the name was drawn, it would take the keys from that
}

void UiWorkspace::fit_frame() {
    if (DocumentView* const v = shared_.view()) v->fit_pending = true;
}

// About the middle of the main window, wherever the canvas is: as in the Java editor.
void UiWorkspace::zoom_actual() {
    const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
    if (DocumentView* const v = shared_.view()) v->transform.zoom_at(1, middle.x, middle.y);
}

void UiWorkspace::toggle_preview() {
    if (Stage* const s = shared_.stage()) s->set_mode(s->mode() == Stage::Mode::preview ? Stage::Mode::design : Stage::Mode::preview);
}

// --- Keys ---

bool UiWorkspace::previewing() const {
    Shared& s = const_cast<Shared&>(shared_);
    return s.designer_focused && s.doc() != nullptr && s.stage()->mode() == Stage::Mode::preview;
}

bool UiWorkspace::takes_keys(std::string_view category) const {
    return (shared_.panel_focused || shared_.designer_focused) && (!previewing() || category == "View" || category == "File");
}

bool UiWorkspace::keeps(const KeyChord&) const { return shared_.keys_claimed || designer_.dragging() || designer_.preview_has_keyboard(); }

// The arrows move what is chosen. As long as one is held it is one step.
void UiWorkspace::keys_left() {
    const ImGuiIO& io = ImGui::GetIO();
    if (!shared_.designer_focused || shared_.doc() == nullptr || previewing() || io.WantTextInput) return;
    const int step = io.KeyShift ? 10 : 1;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) shared_.nudge(-step, 0);
    else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) shared_.nudge(step, 0);
    else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) shared_.nudge(0, -step);
    else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) shared_.nudge(0, step);
    constexpr std::array kArrows{ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    if (std::ranges::none_of(kArrows, [](ImGuiKey k) { return ImGui::IsKeyDown(k); }) && std::ranges::any_of(kArrows, [](ImGuiKey k) { return ImGui::IsKeyReleased(k); })) {
        shared_.end_interaction();
    }
}

// --- What is unsaved ---

bool UiWorkspace::any_unsaved() const {
    return graphs_.unsaved() || std::ranges::any_of(open_.all(), [this](const UiDocumentPtr& d) { return unsaved(*d); });
}

std::string UiWorkspace::flush() {
    const UiDocument* const of = graphs_.document();
    const std::string why = graphs_.unsaved() ? graphs_.apply() : "";
    for (const UiDocumentPtr& d : open_.all()) shared_.flush_pending(*d);
    return why.empty() ? "" : "graphs of " + (of != nullptr ? of->title() : "a document") + ": " + why;
}

std::vector<std::string> UiWorkspace::save_with_project() {
    const std::string graphs = flush();
    std::vector<std::string> failed = open_.save_all();
    if (!graphs.empty()) failed.insert(failed.begin(), graphs);
    project_.entries(true);
    if (on_files) on_files();
    return failed;
}

// --- In the project ---

void UiWorkspace::close_documents() {
    graphs_.close();
    open_.close_all();
}

namespace {

void read_flag(const std::map<std::string, std::string>& from, const char* name, bool& to) {
    if (const auto it = from.find(name); it != from.end() && (it->second == "true" || it->second == "false")) to = it->second == "true";
}

}  // namespace

void UiWorkspace::save_session(ProjectSession& project) {
    SessionState s = project.file().session().value_or(SessionState{});
    s.documents.clear();
    for (const UiDocumentPtr& d : open_.all()) {
        if (!d->path().empty()) s.documents.push_back(project.relative(d->path()));
    }
    const UiDocumentPtr front = open_.active();
    s.active_document = front && !front->path().empty() ? project.relative(front->path()) : "";
    const auto flag = [&](const char* name, bool on) { s.settings[name] = on ? "true" : "false"; };
    flag("showBounds", shared_.show_bounds);
    flag("showFlex", shared_.show_flex);
    flag("showSpacing", shared_.show_spacing);
    flag("showRulers", shared_.show_rulers);
    flag("snapEdges", shared_.snap_edges);
    flag("snapGrid", shared_.snap_grid);
    s.settings["gridStep"] = std::to_string(shared_.grid_step);
    s.settings["renderer"] = shared_.gpu ? "gpu" : "raster";
    project.file().set_session(s);
}

void UiWorkspace::restore_session(const ProjectSession& project) {
    if (!project.is_open()) return;
    project_.game();  // documents with widgets of the game can be read then
    const SessionState s = project.file().session().value_or(SessionState{});
    UiDocumentPtr front;
    for (const std::string& stored : s.documents) {
        const fs::path file = project.resolve(stored);
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) {
            log_warning("The project lists a UI document that no longer exists: {}", stored);
            continue;
        }
        const Documents::Opened o = open_.open(file);
        if (!o.document) continue;
        if (o.recovery) designer_.offer_recovery(o.document, *o.recovery);
        if (stored == s.active_document) front = o.document;
    }
    if (front) open_.activate(front.get());
    read_flag(s.settings, "showBounds", shared_.show_bounds);
    read_flag(s.settings, "showFlex", shared_.show_flex);
    read_flag(s.settings, "showSpacing", shared_.show_spacing);
    read_flag(s.settings, "showRulers", shared_.show_rulers);
    read_flag(s.settings, "snapEdges", shared_.snap_edges);
    read_flag(s.settings, "snapGrid", shared_.snap_grid);
    if (const auto it = s.settings.find("gridStep"); it != s.settings.end()) {
        int step = 0;
        const char* const end = it->second.data() + it->second.size();
        if (const auto r = std::from_chars(it->second.data(), end, step); r.ec == std::errc{} && r.ptr == end) shared_.grid_step = std::clamp(step, 1, 256);
    }
    if (const auto it = s.settings.find("renderer"); it != s.settings.end() && (it->second == "gpu" || it->second == "raster")) shared_.gpu = it->second == "gpu";
}

void UiWorkspace::follow_session() {
    decltype(seen_) now;
    for (const UiDocumentPtr& d : open_.all()) now.emplace_back(d.get(), d->path());
    const UiDocument* const front = shared_.doc();
    if (now == seen_ && front == seen_active_) return;
    seen_ = std::move(now);
    seen_active_ = front;
    if (on_session_change) on_session_change();
}

// --- Its window ---

std::vector<std::string> UiWorkspace::panels() const {
    return {PalettePanel::kTitle, AssetsPanel::kTitle, HierarchyPanel::kTitle, DesignerPanel::kTitle, DetailsPanel::kTitle, StylesPanel::kTitle,
            ScriptPanel::kTitle, DiagnosticsPanel::kTitle, HistoryPanel::kTitle, SpritesPanel::kTitle, TimelinePanel::kTitle};
}

std::vector<JavaPanel> UiWorkspace::java_panels() const {
    std::vector<JavaPanel> out{{DesignerPanel::kTitle, DesignerPanel::kTitle}};  // the one in the middle first
    for (const char* title : {PalettePanel::kTitle, AssetsPanel::kTitle, HierarchyPanel::kTitle, DetailsPanel::kTitle, StylesPanel::kTitle, ScriptPanel::kTitle,
                              DiagnosticsPanel::kTitle, HistoryPanel::kTitle, SpritesPanel::kTitle, TimelinePanel::kTitle}) {
        out.push_back({title, title});
    }
    return out;
}

void UiWorkspace::build_layout(ImGuiID dock_space, ImVec2) {
    ImGui::DockBuilderSetNodeSize(dock_space, ImGui::GetWindowViewport()->WorkSize);  // shares of the whole window, as in the Java editor
    ImGuiID left = 0, rest = 0, right = 0, center = 0, bottom = 0, canvas = 0, below = 0, above = 0;
    ImGui::DockBuilderSplitNode(dock_space, ImGuiDir_Left, 0.18f, &left, &rest);
    ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.27f, &right, &center);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, &bottom, &canvas);
    ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.58f, &below, &above);
    Workspaces::dock_tabs(above, {PalettePanel::kTitle, AssetsPanel::kTitle});
    ImGui::DockBuilderDockWindow(HierarchyPanel::kTitle, below);
    ImGui::DockBuilderDockWindow(DesignerPanel::kTitle, canvas);
    ImGui::DockBuilderDockWindow(DetailsPanel::kTitle, right);
    Workspaces::dock_tabs(bottom, {StylesPanel::kTitle, ScriptPanel::kTitle, DiagnosticsPanel::kTitle, HistoryPanel::kTitle, SpritesPanel::kTitle, TimelinePanel::kTitle});
    if (ImGuiDockNode* const node = ImGui::DockBuilderGetNode(canvas)) node->SetLocalFlags(node->LocalFlags | ImGuiDockNodeFlags_CentralNode | ImGuiDockNodeFlags_NoTabBar);
}

void UiWorkspace::draw_panels(float seconds, bool shown) {
    open_.tick(seconds);
    if (!shown) {
        designer_.draw_nothing();
        timeline_.release_all();
        return follow_session();
    }
    project_.game();  // its widgets are there before a panel lists them
    if (!std::exchange(recovery_offered_, true)) {
        // Of a file that is there it is offered when that is opened.
        std::vector<Recovery::Slot> homeless = open_.recovery().slots();
        std::error_code ec;
        std::erase_if(homeless, [&](const Recovery::Slot& s) { return !s.file.empty() && fs::exists(s.file, ec); });
        if (!homeless.empty()) dialogs_.offer_recovered(std::move(homeless));
    }
    shared_.begin_frame();
    palette_.draw();
    assets_.draw();
    hierarchy_.draw();
    designer_.draw(seconds);
    details_.draw();
    styles_.draw();
    script_.draw();
    diagnostics_.draw();
    history_.draw();
    sprites_.draw();
    timeline_.draw();
    graphs_.draw();
    dialogs_.draw();
    if (std::exchange(shared_.save, false)) save_active();
    if (!shared_.focus.empty()) ImGui::SetWindowFocus(std::exchange(shared_.focus, {}).c_str());
    follow_session();
}

void UiWorkspace::opened(const Documents::Opened& o) {
    if (!o.document) {
        if (shared_.doc() != nullptr) shared_.doc()->message = o.error;
        return;
    }
    if (o.recovery) designer_.offer_recovery(o.document, *o.recovery);
    reveal();
}

bool UiWorkspace::open_file(const fs::path& file, std::string* error) {
    project_.game();  // documents with its widgets can be read then
    const Documents::Opened o = open_.open(file);
    opened(o);
    if (o.document) return true;
    // Whoever asked names the file.
    const std::string lead = "Cannot open " + to_utf8(file.filename()) + ": ";
    if (error != nullptr) *error = o.error.starts_with(lead) ? o.error.substr(lead.size()) : o.error;
    return false;
}

}  // namespace mason::editor
