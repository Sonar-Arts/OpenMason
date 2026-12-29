#include "app/import_dialog.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {

constexpr const char* kOptions = "Import Model##modelImportOptions";
constexpr const char* kProgress = "Importing##modelImportProgress";
constexpr const char* kSummary = "Import Finished##modelImportSummary";
constexpr float kWidth = 460;
constexpr int kTextureLimits[] = {0, 256, 512, 1024, 2048, 4096};
constexpr const char* kTextureLabels[] = {"Unlimited", "256", "512", "1024", "2048", "4096"};

std::string plural(int n, const char* word) {
    return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

std::string summary(const Imported& in) {
    std::vector<std::string> parts{plural(in.parts, "part"), plural(in.faces, "face"), plural(in.materials, "material")};
    if (in.bones > 0) parts.push_back(plural(in.bones, "bone"));
    if (in.shape_keys > 0) parts.push_back(plural(in.shape_keys, "morph"));
    if (in.vertex_groups > 0) parts.push_back(plural(in.vertex_groups, "vertex group"));
    if (!in.clips.empty()) parts.push_back(plural(static_cast<int>(in.clips.size()), "clip"));
    std::string out;
    for (const std::string& part : parts) {
        if (!out.empty()) out += ", ";
        out += part;
    }
    return out;
}

}  // namespace

ImportDialog::ImportDialog(FileDialog& files, std::function<fs::path()> project) : files_(files), project_(std::move(project)) {}

ImportDialog::~ImportDialog() { wait(); }

void ImportDialog::wait() {
    if (worker_.joinable()) worker_.join();
}

void ImportDialog::close() {
    phase_ = Phase::closed;
    popup_pending_ = false;
    source_.clear();
    imported_.reset();
    saved_clips_.clear();
    error_.clear();
}

void ImportDialog::start(fs::path folder) {
    wait();
    close();
    {
        std::lock_guard lock(pending_mutex_);
        pending_ = Pending{};
    }
    phase_ = Phase::file;
    files_.open_file("Import Model", std::move(folder), {".gltf", ".glb", ".obj"}, [this](const fs::path& file) {
        source_ = file;
        error_.clear();
        imported_.reset();
        phase_ = Phase::options;
        popup_pending_ = true;
    });
}

void ImportDialog::start_import() {
    wait();
    imported_.reset();
    saved_clips_.clear();
    error_.clear();
    {
        std::lock_guard lock(pending_mutex_);
        pending_ = Pending{};
    }
    phase_ = Phase::importing;
    popup_pending_ = true;
    began_ = ImGui::GetTime();
    if (say) say("Importing " + to_utf8(source_.filename()) + "...");
    const fs::path file = source_;
    const ImportOptions options = options_;
    worker_ = std::jthread([this, file, options]() {
        std::optional<Imported> model;
        std::string error;
        try {
            model = import_model(file, options);
        } catch (const std::exception& e) {
            error = e.what();
        } catch (...) {
            error = "unknown import error";
        }
        std::lock_guard lock(pending_mutex_);
        pending_.model = std::move(model);
        pending_.error = std::move(error);
        pending_.done = true;
    });
}

bool ImportDialog::take_finished() {
    std::optional<Imported> model;
    std::string error;
    {
        std::lock_guard lock(pending_mutex_);
        if (!pending_.done) return false;
        model = std::move(pending_.model);
        error = std::move(pending_.error);
        pending_.model.reset();
        pending_.error.clear();
        pending_.done = false;
    }
    if (worker_.joinable()) worker_.join();
    imported_ = std::move(model);
    error_ = std::move(error);
    if (!imported_) error_ = "Import failed: " + (error_.empty() ? "unknown error" : error_);
    return true;
}

void ImportDialog::draw() {
    // Editor and Hub draw the shared FileDialog first; drawing it here would draw it twice.
    if (phase_ == Phase::file && !files_.is_open()) phase_ = Phase::closed;
    switch (phase_) {
        case Phase::options:
            draw_options();
            break;
        case Phase::importing:
            draw_importing();
            break;
        case Phase::summary:
            draw_summary();
            break;
        case Phase::closed:
        case Phase::file:
            break;
    }
}

void ImportDialog::draw_options() {
    if (popup_pending_) {
        ImGui::OpenPopup(kOptions);
        popup_pending_ = false;
    }
    if (!begin_dialog(kOptions, kWidth)) return;
    const std::string file = to_utf8(source_.filename());
    ImGui::TextWrapped("Import %s as a new, unsaved model.", file.c_str());
    ImGui::TextDisabled("%s", to_utf8(source_).c_str());
    ImGui::Spacing();

    ImGui::SetNextItemWidth(points(120));
    ImGui::InputFloat("Unit scale", &options_.unit_scale, 0.1f, 1.f, "%.4f");
    if (options_.unit_scale <= 0.f) options_.unit_scale = 1.f;
    ImGui::Checkbox("Turn to Open Mason axes (-Z forward)", &options_.openmason_axes);
    ImGui::Checkbox("Merge triangles into quads", &options_.merge_quads);
    ImGui::Checkbox("One part per mesh node", &options_.part_per_node);
    ImGui::Checkbox("Animations", &options_.animations);
    ImGui::Checkbox("Shape keys (morphs)", &options_.shape_keys);
    ImGui::Checkbox("Vertex groups", &options_.vertex_groups);

    int texture = 0;
    for (int i = 0; i < 6; ++i) {
        if (options_.max_texture == kTextureLimits[i]) texture = i;
    }
    options_.max_texture = kTextureLimits[texture];
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::BeginCombo("Max texture size", kTextureLabels[texture])) {
        for (int i = 0; i < 6; ++i) {
            if (ImGui::Selectable(kTextureLabels[i], i == texture)) options_.max_texture = kTextureLimits[i];
        }
        ImGui::EndCombo();
    }

    const bool has_project = project_ && !project_().empty();
    if (has_project) {
        ImGui::BeginDisabled(!options_.animations);
        ImGui::Checkbox("Save animation clips to the project (Animations/)", &options_.save_clips);
        ImGui::EndDisabled();
    } else if (options_.animations) {
        ImGui::TextDisabled("No project is open: animation clips are not saved.");
    }

    DialogButtons buttons;
    const bool start = buttons.primary("Import");
    const bool cancel = buttons.cancel();
    if (start || cancel) ImGui::CloseCurrentPopup();
    end_dialog();
    if (start) start_import();
    else if (cancel) close();
}

void ImportDialog::draw_importing() {
    if (popup_pending_) {
        ImGui::OpenPopup(kProgress);
        popup_pending_ = false;
    }
    if (!begin_dialog(kProgress, kWidth)) return;
    if (take_finished()) {
        phase_ = Phase::summary;
        popup_pending_ = true;
        ImGui::CloseCurrentPopup();
        end_dialog();
        return finish();
    }
    ImGui::TextWrapped("Importing %s...", to_utf8(source_.filename()).c_str());
    ImGui::TextDisabled("%.1f s", ImGui::GetTime() - began_);
    end_dialog();
}

// It opens by itself; the summary tells of it.
void ImportDialog::finish() {
    if (imported_ && on_done) {
        std::string error;
        if (!on_done(*imported_, source_, &error)) error_ = "Import failed: " + error;
    }
    const std::string file = to_utf8(source_.filename());
    if (!error_.empty()) {
        if (say) say(error_);
        return;
    }
    const fs::path project = project_ ? project_() : fs::path{};
    if (options_.save_clips && options_.animations && !imported_->clips.empty() && !project.empty()) {
        try {
            saved_clips_ = write_clips(*imported_, project / "Animations");
        } catch (const std::exception& e) {
            imported_->warnings.push_back("Animation clips not saved: " + std::string(e.what()));
        }
    }
    std::string text = "Imported " + file + " (" + summary(*imported_) + ")";
    if (!imported_->warnings.empty()) text += ", " + std::to_string(imported_->warnings.size()) + " warning(s)";
    if (!saved_clips_.empty()) text += ", " + std::to_string(saved_clips_.size()) + " clip(s) saved";
    if (say) say(text + " - use Save As to keep it");
}

void ImportDialog::draw_summary() {
    if (popup_pending_) {
        ImGui::OpenPopup(kSummary);
        popup_pending_ = false;
    }
    if (!begin_dialog(kSummary, kWidth)) return;
    if (error_.empty()) {
        toned_text(Tone::success, "Imported " + to_utf8(source_.filename()) + ": " + summary(*imported_) + ".");
        ImGui::TextWrapped("The model is open as an unsaved copy - use Save Model As to keep it.");
    } else {
        toned_text(Tone::error, error_);
    }
    if (imported_ && !imported_->clips.empty()) {
        ImGui::Spacing();
        if (saved_clips_.empty()) {
            std::string names;
            for (const Imported::Clip& clip : imported_->clips) names += (names.empty() ? "" : ", ") + clip.name;
            ImGui::TextWrapped("%zu animation clip(s) were not saved: %s", imported_->clips.size(), names.c_str());
        } else {
            ImGui::TextWrapped("Saved %zu animation clip(s):", saved_clips_.size());
            for (const fs::path& path : saved_clips_) ImGui::BulletText("%s", to_utf8(path.filename()).c_str());
        }
    }
    if (imported_ && !imported_->warnings.empty()) {
        ImGui::Spacing();
        toned_text(Tone::warning, std::to_string(imported_->warnings.size()) + " warning(s):");
        const float height = std::min(180.f, static_cast<float>(imported_->warnings.size()) * 22.f + 8.f);
        if (ImGui::BeginChild("##importWarnings", {points(kWidth - 20), points(height)}, ImGuiChildFlags_Borders)) {
            for (const std::string& warning : imported_->warnings) ImGui::TextWrapped("%s", warning.c_str());
        }
        ImGui::EndChild();
    }
    DialogButtons buttons;
    if (buttons.primary("Close")) {
        close();
        ImGui::CloseCurrentPopup();
    }
    end_dialog();
}

}  // namespace mason::editor
