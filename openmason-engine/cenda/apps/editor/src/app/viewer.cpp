#include "app/viewer.hpp"

#include "app/schema_editor.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"
#include "core/project.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor {

namespace {
constexpr const char *kFiles = "Project Browser###viewer.browser", *kView = "Model###viewer.view", *kInspector = "Inspector###viewer.inspector",
                     *kLog = "Log###viewer.log";
}

Viewer::Viewer(const Contributions& known, const GameTargets& targets, ProjectSession& session, const Preferences& preferences,
               ProjectBrowser& browser)
    : known_(known), targets_(targets), session_(session), preferences_(preferences), browser_(browser) {}

Viewer::~Viewer() = default;

bool Viewer::open(const fs::path& file) {
    message_.clear();
    try {
        auto bytes = read_file(file);
        if (!bytes) {
            // Not on disk: a file of the game a plugin carries.
            const GameTarget* t = targets_.active();
            if (t && file.is_relative()) bytes = targets_.read(*t, to_utf8(file));
        }
        if (!bytes) throw std::runtime_error("cannot be read");
        ModelFile opened = ModelFile::open(file, std::move(*bytes), known_);
        ModelAsset asset = opened.model({}, {});
        file_ = std::move(opened);
        variant_.clear();
        state_.clear();
        clip_.reset();
        left_out_.clear();
        time_ = 0;
        model_.reset();
        table_.reset();
        asset_ = std::move(asset);
        selected_ = -1;
        parts_.clear();
        for (const ModelPart& p : asset_->parts) parts_.push_back(p.visible);
        log_info("Opened {}: {} triangles, {} parts, {} bones", to_utf8(file.filename()), asset_->indices.size() / 3, asset_->parts.size(),
                 asset_->bones.size());
        return true;
    } catch (const std::exception& e) {
        message_ = to_utf8(file.filename()) + ": " + e.what();
        log_error("{}", message_);
        return false;
    }
}

void Viewer::close() {
    file_.reset();
    asset_.reset();
    clip_.reset();
    left_out_.clear();
    model_.reset();
    table_.reset();
    selected_ = -1;
    message_.clear();
}

bool Viewer::open_file(const fs::path& file, std::string* error) {
    if (!open(file)) {
        if (error) *error = message_;
        return false;
    }
    // The project remembers a model of its own; a game's container is only looked at.
    if (file_->type() == "omo") session_.mark_dirty();
    return true;
}

bool Viewer::keeps(const KeyChord& key) const {
    return panel_.keeps(key);
}

void Viewer::save_session(ProjectSession& project) {
    ProjectFile& f = project.file();
    f.set_camera({camera_.mode() == Camera::Mode::walk ? "FIRST_PERSON" : "ARCBALL", camera_.distance(), camera_.pitch(), camera_.yaw(),
                  camera_.fov()});
    // The Model workspace has a grid and textures of its own: only what was changed here is ours to write.
    ViewportState view = f.viewport();
    if (options_.grid != stored_.grid) view.grid = options_.grid;
    if (options_.unrendered != stored_.unrendered) view.unrendered = options_.unrendered;
    f.set_viewport(view);
    stored_.grid = options_.grid;
    stored_.unrendered = options_.unrendered;
    if (file_ && file_->type() == "omo") f.set_model(project.relative(file_->path()), to_utf8(file_->path().stem()));
}

void Viewer::restore_session(const ProjectSession& project) {
    close();
    if (!project.is_open()) return;
    const CameraState c = project.file().camera();
    camera_.set_mode(c.mode == "FIRST_PERSON" ? Camera::Mode::walk : Camera::Mode::orbit);
    camera_.set(c.distance, c.pitch, c.yaw, c.fov);
    camera_.set_target({});
    stored_ = project.file().viewport();
    options_.grid = stored_.grid;
    options_.unrendered = stored_.unrendered;
    // A project's model is the Model workspace's to open; only one kept in a game's container is looked at here.
    if (const fs::path model = project.resolve(project.file().model()); !model.empty() && lower(to_utf8(model.extension())) != ".omo") open(model);
}

// The model of the variant and state in use.
bool Viewer::load() {
    try {
        ModelAsset asset = file_->model(variant_, state_);
        if (asset.parts.size() != parts_.size()) {
            parts_.clear();
            for (const ModelPart& p : asset.parts) parts_.push_back(p.visible);
            selected_ = -1;
        }
        model_.reset();
        table_.reset();
        asset_ = std::move(asset);
        return true;
    } catch (const std::exception& e) {
        message_ = e.what();
        log_error("{}: {}", file_->title(), message_);
        return false;
    }
}

bool Viewer::show_variant(const std::string& variant) {
    if (!file_ || (!variant.empty() && std::ranges::find(file_->variants(), variant) == file_->variants().end())) return false;
    variant_ = variant;
    return load();
}

bool Viewer::show_state(const std::string& state) {
    if (!file_ || (!state.empty() && std::ranges::find(file_->states(), state) == file_->states().end())) return false;
    const bool other_model = file_->has_model(state) || file_->has_model(state_);
    state_ = state;
    clip_.reset();
    left_out_.clear();
    time_ = 0;
    try {
        if (file_->has_clip(state)) {
            clip_ = file_->clip(state);
            left_out_ = file_->left_out(*clip_);
            if (!left_out_.empty()) log_warning("{}, {}: {}", file_->title(), state, left_out_);
        }
    } catch (const std::exception& e) {
        message_ = state + ": " + e.what();
        log_error("{}", message_);
    }
    return !other_model || load();
}

void Viewer::frame_model() {
    if (asset_) camera_.frame(asset_->low, asset_->high);
}

Viewport& Viewer::render(int width, int height) {
    Viewport& view = panel_.viewport();
    if (asset_ && !model_) {
        model_ = std::make_unique<GpuModel>(*asset_);
        table_ = std::make_unique<GpuPickTable>(pick_table(*asset_));
    }
    const Scene s = scene();
    if (selected_ >= 0) {
        std::vector<bool> only(parts_.size());
        only[static_cast<std::size_t>(selected_)] = parts_[static_cast<std::size_t>(selected_)];
        view.outline(s, only, {{1, 0.62f, 0.15f, 0.9f}, 1, 0, 0, 0});
    }
    view.render(width, height, camera_, {&s, 1}, options_);
    return view;
}

void Viewer::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock;
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.24f, nullptr, &middle);
    const ImGuiID below = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, 0.32f, nullptr, &middle);
    ImGui::DockBuilderDockWindow(kView, middle);
    ImGui::DockBuilderDockWindow(kInspector, right);
    ImGui::DockBuilderDockWindow(kFiles, below);
    ImGui::DockBuilderDockWindow(kLog, below);
    Workspaces::show_first(below, kFiles);
}

std::vector<std::string> Viewer::panels() const { return {kFiles, kView, kInspector, kLog}; }

void Viewer::draw_toolbar() {
    const auto toggle = [](const char* label, bool& on, const char* what) {
        ImGui::Checkbox(label, &on);
        help(what);
        ImGui::SameLine();
    };
    ImGui::BeginDisabled(!asset_);
    if (ImGui::Button("Frame")) frame_model();
    help("Look at the whole model");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Reset View")) camera_.reset();
    ImGui::SameLine();
    bool walk = camera_.mode() == Camera::Mode::walk;
    toggle("First Person", walk, "Look around from one place; W A S D, Space and Ctrl move");
    if (walk != (camera_.mode() == Camera::Mode::walk)) {
        camera_.set_mode(walk ? Camera::Mode::walk : Camera::Mode::orbit);
        session_.mark_dirty();
    }
    bool grid = options_.grid, unrendered = options_.unrendered;
    toggle("Grid", grid, "The ground, one line a block");
    toggle("Unrendered", unrendered, "The shape alone, without textures");
    toggle("Edges", options_.wireframe, "The model's triangles");
    if (grid != options_.grid || unrendered != options_.unrendered) session_.mark_dirty();
    options_.grid = grid;
    options_.unrendered = unrendered;
    if (file_) ImGui::TextDisabled("%s", file_->object_id().empty() ? file_->title().c_str() : file_->object_id().c_str());
    else ImGui::NewLine();
}

void Viewer::draw_panels(float seconds, bool shown) {
    camera_.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
    camera_.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
    camera_.update(seconds);
    if (clip_ && playing_) {
        time_ += seconds;
        if (clip_->duration > 0) time_ = clip_->loop ? std::fmod(time_, clip_->duration) : std::min(time_, clip_->duration);
    }
    if (!shown) return;
    // The first time, ImGui gives each the focus as it comes, and shows the last in its place: the project, not the log.
    if (ImGui::Begin(kLog)) draw_log();
    ImGui::End();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool view = ImGui::Begin(kView);
    ImGui::PopStyleVar();
    if (view) draw_viewport();
    ImGui::End();
    if (ImGui::Begin(kInspector)) draw_inspector();
    ImGui::End();
    if (ImGui::Begin(kFiles, nullptr, ProjectBrowser::kPanelFlags)) browser_.draw_with_game();
    ImGui::End();
}

Scene Viewer::scene() const {
    if (!asset_ || !model_) return {};
    return {&*asset_, model_.get(), &parts_, clip_ ? clip_->clip.get() : nullptr, time_, identity(), table_.get()};
}

void Viewer::draw_viewport() {
    const ViewportPanel::Result r = panel_.draw(camera_, [this](int width, int height) { render(width, height); });
    if (r.size.x < 1 || r.size.y < 1) return;
    if (r.clicked) {
        const Picked p = panel_.viewport().pick(*r.mouse);
        selected_ = p.face ? asset_->faces[static_cast<std::size_t>(p.face.id)].part : -1;
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto file = accept_asset(takes); file && on_drop) on_drop(file->path);
        ImGui::EndDragDropTarget();
    }
    if (!asset_) {
        const char* text = message_.empty() ? "Open a model from the project, or drop a file here" : message_.c_str();
        const ImVec2 w = ImGui::CalcTextSize(text, nullptr, false, r.size.x * 0.8f);
        ImGui::GetWindowDrawList()->AddText(nullptr, 0, {r.at.x + (r.size.x - w.x) / 2, r.at.y + r.size.y * 0.4f}, IM_COL32(230, 230, 235, 220),
                                            text, nullptr, r.size.x * 0.8f);
    }
}

void Viewer::draw_inspector() {
    if (!file_ || !asset_) return hint("Nothing is open.");
    const auto row = [](const char* name, const std::string& value) {
        ImGui::TextDisabled("%s", name);
        ImGui::SameLine(ImGui::GetFontSize() * 7);
        ImGui::TextWrapped("%s", value.c_str());
    };
    const auto choose = [](const char* label, const char* none, const std::vector<std::string>& names, const std::string& now, const auto& pick) {
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 5);
        if (!ImGui::BeginCombo(label, now.empty() ? none : now.c_str())) return;
        if (ImGui::Selectable(none, now.empty())) pick(std::string());
        for (const std::string& n : names) {
            if (ImGui::Selectable(n.c_str(), n == now)) pick(n);
        }
        ImGui::EndCombo();
    };
    section(file_->title().c_str());
    if (!file_->object_id().empty()) row("Id", file_->object_id());
    row("File", to_utf8(file_->path().filename()));
    help(to_utf8(file_->path()));
    row("Triangles", std::to_string(asset_->indices.size() / 3));
    row("Size", std::format("{:.3g} x {:.3g} x {:.3g} blocks", asset_->high[0] - asset_->low[0], asset_->high[1] - asset_->low[1],
                            asset_->high[2] - asset_->low[2]));
    if (!message_.empty()) toned_text(Tone::error, message_);
    if (!file_->variants().empty()) {
        // A copy: what is chosen replaces what the list belongs to.
        choose("Variant", "Default", file_->variants(), variant_, [this](const std::string& v) { show_variant(v); });
    }
    if (!file_->states().empty()) choose("State", "None", file_->states(), state_, [this](const std::string& s) { show_state(s); });
    if (clip_) {
        if (ImGui::Button(playing_ ? "Pause" : "Play")) toggle_play();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##time", &time_, 0, clip_->duration, "%.2f s")) playing_ = false;
        if (!left_out_.empty()) toned_text(Tone::warning, state_ + ": " + left_out_);
    }
    std::vector<const AssetSection*> sections;
    for (const AssetSection* s : known_.asset_sections.all()) {
        if (s->file_type == file_->type()) sections.push_back(s);
    }
    std::ranges::stable_sort(sections, {}, &AssetSection::order);
    for (const AssetSection* s : sections) {
        for (const std::string& pointer : s->pointers) {
            Value v = file_->manifest().at_pointer(pointer);
            if (v.is_null()) continue;
            if (ImGui::CollapsingHeader(s->title.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::PushID(s->id.c_str());
                SchemaEditor{.read_only = true}.draw(s->schema, v);
                for (const std::string& wrong : s->schema.check(v)) toned_text(Tone::warning, wrong);
                ImGui::PopID();
            }
            break;
        }
    }
    if (ImGui::CollapsingHeader(std::format("Parts ({})###parts", asset_->parts.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        for (std::size_t i = 0; i < asset_->parts.size(); ++i) {
            const ModelPart& p = asset_->parts[i];
            bool shows = parts_[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Checkbox("##shows", &shows)) parts_[i] = shows;
            ImGui::SameLine();
            const bool chosen = selected_ == static_cast<int>(i);
            if (ImGui::Selectable(p.name.empty() ? p.id.c_str() : p.name.c_str(), chosen)) selected_ = chosen ? -1 : static_cast<int>(i);
            help(std::format("{} triangles", p.triangles));
            ImGui::PopID();
        }
    }
    if (!asset_->materials.empty() && ImGui::CollapsingHeader(std::format("Materials ({})###materials", asset_->materials.size()).c_str())) {
        for (const auto& [id, m] : asset_->materials) ImGui::BulletText("%s  %d x %d", m.name.c_str(), m.image.width, m.image.height);
    }
    if (!asset_->bones.empty() && ImGui::CollapsingHeader(std::format("Bones ({})###bones", asset_->bones.size()).c_str())) {
        for (const ModelBone& b : asset_->bones) ImGui::BulletText("%s", b.name.c_str());
    }
    if (!asset_->sockets.empty() && ImGui::CollapsingHeader(std::format("Attachment Points ({})###sockets", asset_->sockets.size()).c_str())) {
        for (const ModelSocket& s : asset_->sockets) ImGui::BulletText("%s", s.name.c_str());
    }
}

void Viewer::draw_log() {
    for (const LogLine& l : Log::instance().lines()) {
        if (l.level == Level::info) ImGui::TextWrapped("%s", l.text.c_str());
        else toned_text(l.level == Level::error ? Tone::error : Tone::warning, l.text);
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1);
}

}  // namespace mason::editor
