#include "app/viewer.hpp"

#include "app/schema_editor.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"
#include "core/project.hpp"
#include "view/viewport.hpp"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace mason::editor {

namespace {
constexpr const char *kFiles = "Files###viewer.files", *kView = "Model###viewer.view", *kInspector = "Inspector###viewer.inspector",
                     *kLog = "Log###viewer.log";
}

Viewer::Viewer(const Contributions& known, const GameTargets& targets, ProjectSession& session, const Preferences& preferences)
    : known_(known), targets_(targets), session_(session), preferences_(preferences), options_(std::make_unique<ViewOptions>()) {}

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
        time_ = 0;
        model_.reset();
        asset_ = std::move(asset);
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
    model_.reset();
    message_.clear();
}

// The model of the variant and state in use.
bool Viewer::load() {
    try {
        ModelAsset asset = file_->model(variant_, state_);
        if (asset.parts.size() != parts_.size()) {
            parts_.clear();
            for (const ModelPart& p : asset.parts) parts_.push_back(p.visible);
        }
        model_.reset();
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
    time_ = 0;
    try {
        if (file_->has_clip(state)) clip_ = file_->clip(state);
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
    if (!viewport_) viewport_ = std::make_unique<Viewport>();
    if (asset_ && !model_) model_ = std::make_unique<GpuModel>(*asset_);
    viewport_->render(width, height, camera_, {asset_ ? &*asset_ : nullptr, model_.get(), &parts_, clip_ ? clip_->clip.get() : nullptr, time_},
                      *options_);
    return *viewport_;
}

void Viewer::build_layout(ImGuiID dock, ImVec2) {
    ImGuiID middle = dock;
    const ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.2f, nullptr, &middle);
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.27f, nullptr, &middle);
    const ImGuiID below = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.25f, nullptr, nullptr);
    ImGui::DockBuilderDockWindow(kView, middle);
    ImGui::DockBuilderDockWindow(kInspector, right);
    ImGui::DockBuilderDockWindow(kLog, below);
    // The rest of the left side: the split made a new node of it.
    const ImGuiDockNode* bottom = ImGui::DockBuilderGetNode(below);
    ImGui::DockBuilderDockWindow(kFiles, bottom->ParentNode->ChildNodes[0]->ID);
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
    bool grid = options_->grid, unrendered = options_->unrendered;
    toggle("Grid", grid, "The ground, one line a block");
    toggle("Unrendered", unrendered, "The shape alone, without textures");
    toggle("Edges", options_->wireframe, "The model's triangles");
    if (grid != options_->grid || unrendered != options_->unrendered) session_.mark_dirty();
    options_->grid = grid;
    options_->unrendered = unrendered;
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool view = ImGui::Begin(kView);
    ImGui::PopStyleVar();
    if (view) draw_viewport(seconds);
    ImGui::End();
    if (ImGui::Begin(kFiles)) draw_files();
    ImGui::End();
    if (ImGui::Begin(kInspector)) draw_inspector();
    ImGui::End();
    if (ImGui::Begin(kLog)) draw_log();
    ImGui::End();
}

void Viewer::draw_viewport(float) {
    const ImVec2 size = ImGui::GetContentRegionAvail(), at = ImGui::GetCursorScreenPos();
    if (size.x < 1 || size.y < 1) return;
    // A viewport only knows its own scale when panels may leave the main window.
    const float own = ImGui::GetWindowViewport()->FramebufferScale.x;
    const float scale = own > 0 ? own : ImGui::GetIO().DisplayFramebufferScale.x;
    const Viewport& v = render(static_cast<int>(size.x * scale), static_cast<int>(size.y * scale));
    // GL's rows go upwards.
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(v.texture()), at, {at.x + size.x, at.y + size.y}, {0, 1}, {1, 0});
    ImGui::InvisibleButton("##view", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive()) {
        constexpr float turn = 0.1f;  // degrees a pixel, before the sensitivity
        const bool pan = ImGui::IsMouseDown(ImGuiMouseButton_Middle) || io.KeyShift;
        if (pan) camera_.pan(io.MouseDelta.x, io.MouseDelta.y);
        else camera_.rotate(io.MouseDelta.x * turn, -io.MouseDelta.y * turn);
    }
    if (ImGui::IsItemHovered() && io.MouseWheel != 0) camera_.zoom(-io.MouseWheel);
    if (!asset_) {
        const char* text = message_.empty() ? "Open a model from the list, or drop a file here" : message_.c_str();
        const ImVec2 w = ImGui::CalcTextSize(text, nullptr, false, size.x * 0.8f);
        ImGui::GetWindowDrawList()->AddText(nullptr, 0, {at.x + (size.x - w.x) / 2, at.y + size.y * 0.4f}, IM_COL32(230, 230, 235, 220), text,
                                            nullptr, size.x * 0.8f);
    }
}

const Viewer::Files& Viewer::files() {
    if (files_) return *files_;
    Files f;
    const auto by_name = [](const Listed& a, const Listed& b) {
        return a.folder != b.folder ? a.folder < b.folder : lower(a.name) < lower(b.name);
    };
    if (session_.is_open()) {
        const auto source = open_folder(session_.root());
        for (const std::string& name : source->list("")) {
            const fs::path p = from_utf8(name);
            if (name.starts_with("Backups/") || !ModelFile::can_open(p, known_)) continue;
            f.project.push_back({to_utf8(p.filename()), to_utf8(p.parent_path()), session_.root() / p, {}});
        }
        std::ranges::sort(f.project, by_name);
    }
    if (const GameTarget* t = targets_.active()) {
        f.game_name = t->name;
        const fs::path tree = targets_.place(*t).tree;
        std::set<std::string> seen;
        for (const ModelContainer* c : known_.containers.all()) {
            for (const std::string& folder : t->folders_of(c->id)) {
                for (const std::string& name : targets_.list(*t, folder)) {
                    const fs::path p = from_utf8(name);
                    if (!ModelFile::can_open(p, known_) || !seen.insert(name).second) continue;
                    f.game.push_back({to_utf8(p.filename()), to_utf8(p.parent_path()), tree.empty() ? p : tree / p, tree.empty() ? name : ""});
                }
            }
        }
        std::ranges::sort(f.game, by_name);
    }
    return files_.emplace(std::move(f));
}

void Viewer::list(const char* id, const std::vector<Listed>& entries) {
    if (!ImGui::BeginChild(id)) return ImGui::EndChild();
    const std::string wanted = lower(search_);
    std::string folder = "\n";
    bool open = true;
    for (const Listed& e : entries) {
        if (!wanted.empty() && !lower(e.name).contains(wanted)) continue;
        if (e.folder != folder) {
            folder = e.folder;
            open = folder.empty() || ImGui::CollapsingHeader(folder.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        }
        if (!open) continue;
        ImGui::PushID(e.folder.c_str());
        if (ImGui::Selectable(e.name.c_str(), file_ && file_->path() == e.path) && on_open) on_open(e.path);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void Viewer::draw_files() {
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Refresh").x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##search", "Search", &search_);
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refresh_files();
    const Files& f = files();
    if (!ImGui::BeginTabBar("##sources")) return;
    if (ImGui::BeginTabItem("Project")) {
        if (!session_.is_open()) hint("No project is open.");
        else if (f.project.empty()) hint("The project has no models yet.");
        else list("##project", f.project);
        ImGui::EndTabItem();
    }
    if (!f.game_name.empty() && ImGui::BeginTabItem((f.game_name + "###game").c_str())) {
        if (f.game.empty()) hint("Its resources were not found. Preferences has a page for the game.");
        else list("##game", f.game);
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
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
                SchemaEditor{true, {}}.draw(s->schema, v);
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
            if (ImGui::Checkbox(p.name.empty() ? p.id.c_str() : p.name.c_str(), &shows)) parts_[i] = shows;
            help(std::format("{} triangles", p.triangles));
            ImGui::PopID();
        }
    }
    if (!asset_->materials.empty() && ImGui::CollapsingHeader(std::format("Materials ({})###materials", asset_->materials.size()).c_str())) {
        for (const auto& [id, m] : asset_->materials) ImGui::BulletText("%s  %d x %d", m.name.c_str(), m.image.width, m.image.height);
    }
    if (!asset_->bones.empty() && ImGui::CollapsingHeader(std::format("Bones ({})###bones", asset_->bones.size()).c_str())) {
        for (const std::string& b : asset_->bones) ImGui::BulletText("%s", b.c_str());
    }
    if (!asset_->sockets.empty() && ImGui::CollapsingHeader(std::format("Attachment Points ({})###sockets", asset_->sockets.size()).c_str())) {
        for (const std::string& s : asset_->sockets) ImGui::BulletText("%s", s.c_str());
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
