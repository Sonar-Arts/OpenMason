#include "app/import_dialog.hpp"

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
    clip_error_.clear();
    opened_ = false;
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
    clip_error_.clear();
    opened_ = false;
    {
        std::lock_guard lock(pending_mutex_);
        pending_ = Pending{};
    }
    phase_ = Phase::importing;
    popup_pending_ = true;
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
    if (!imported_ && error_.empty()) error_ = "Import failed: unknown error";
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
    const float em = ImGui::GetFontSize();
    const std::string file = to_utf8(source_.filename());
    ImGui::TextWrapped("Import %s as a new, unsaved model.", file.c_str());
    ImGui::TextDisabled("%s", to_utf8(source_).c_str());
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::Spacing();

    ImGui::SetNextItemWidth(em * 8);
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
    ImGui::SetNextItemWidth(em * 8);
    if (ImGui::BeginCombo("Max texture size", kTextureLabels[texture])) {
        for (int i = 0; i < 6; ++i) {
            if (ImGui::Selectable(kTextureLabels[i], i == texture)) options_.max_texture = kTextureLimits[i];
        }
        ImGui::EndCombo();
    }

    const fs::path project = project_ ? project_() : fs::path{};
    const bool has_project = !project.empty();
    ImGui::BeginDisabled(!has_project || !options_.animations);
    ImGui::Checkbox("Save animation clips to the project (Animations/)", &options_.save_clips);
    ImGui::EndDisabled();
    if (!has_project && options_.animations) hint("No project is open: animation clips are not saved.");

    ImGui::Spacing();
    const bool confirmed = dialog_confirmed(), cancelled = dialog_cancelled();
    if (primary_button("Import", {em * 8, 0}) || confirmed) {
        start_import();
        ImGui::CloseCurrentPopup();
        end_dialog();
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em * 8, 0}) || cancelled) {
        close();
        ImGui::CloseCurrentPopup();
    }
    end_dialog();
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
        return;
    }
    ImGui::TextUnformatted("Converting...");
    ImGui::TextDisabled("%s", to_utf8(source_.filename()).c_str());
    end_dialog();
}

void ImportDialog::open_model() {
    if (!imported_ || opened_) return;
    clip_error_.clear();
    saved_clips_.clear();
    if (options_.save_clips && options_.animations && !imported_->clips.empty()) {
        const fs::path project = project_ ? project_() : fs::path{};
        if (!project.empty()) {
            try {
                saved_clips_ = write_clips(*imported_, project / "Animations");
            } catch (const std::exception& e) {
                clip_error_ = "Animation clips not saved: " + std::string(e.what());
            }
        }
    }
    opened_ = true;
    if (on_done) on_done(*imported_, source_);
}

void ImportDialog::draw_summary() {
    if (popup_pending_) {
        ImGui::OpenPopup(kSummary);
        popup_pending_ = false;
    }
    if (!begin_dialog(kSummary, kWidth)) return;
    const float em = ImGui::GetFontSize();
    const bool confirmed = dialog_confirmed(), cancelled = dialog_cancelled();
    if (!imported_) {
        toned_text(Tone::error, error_.empty() ? "Import failed." : error_);
        if (ImGui::Button("Back", {em * 8, 0}) || confirmed || cancelled) {
            phase_ = Phase::options;
            popup_pending_ = true;
            ImGui::CloseCurrentPopup();
        } else {
            ImGui::SameLine();
            if (ImGui::Button("Close", {em * 8, 0})) {
                close();
                ImGui::CloseCurrentPopup();
            }
        }
        end_dialog();
        return;
    }

    toned_text(Tone::success, "Imported " + to_utf8(source_.filename()) + ": " + summary(*imported_) + ".");
    if (!imported_->clips.empty()) {
        ImGui::Spacing();
        if (saved_clips_.empty()) {
            ImGui::TextUnformatted("Animation clips:");
            for (const Imported::Clip& clip : imported_->clips) ImGui::BulletText("%s", clip.name.c_str());
        } else {
            ImGui::TextUnformatted("Saved animation clips:");
            for (const fs::path& path : saved_clips_) {
                const std::string name = to_utf8(path.filename());
                ImGui::BulletText("%s", name.c_str());
            }
        }
    }
    if (!clip_error_.empty()) toned_text(Tone::error, clip_error_);
    if (!imported_->warnings.empty()) {
        ImGui::Spacing();
        toned_text(Tone::warning, std::to_string(imported_->warnings.size()) + " warning(s):");
        const float rows = static_cast<float>(imported_->warnings.size());
        const float height = std::min(180.f, rows * 22.f + 8.f);
        if (ImGui::BeginChild("##importWarnings", {kWidth - 20.f, height}, ImGuiChildFlags_Borders)) {
            for (const std::string& warning : imported_->warnings) ImGui::TextWrapped("%s", warning.c_str());
        }
        ImGui::EndChild();
    }

    ImGui::Spacing();
    ImGui::BeginDisabled(opened_);
    const bool open = primary_button("Open", {em * 8, 0}) || (!opened_ && confirmed);
    ImGui::EndDisabled();
    if (open) open_model();
    ImGui::SameLine();
    const bool finished = open && clip_error_.empty();  // else somebody has to read why the clips are missing
    if (ImGui::Button("Close", {em * 8, 0}) || cancelled || finished || (opened_ && confirmed && !open)) {
        close();
        ImGui::CloseCurrentPopup();
    }
    end_dialog();
}

}  // namespace mason::editor
