#include "app/fx_workspace.hpp"

#include "app/document_tabs.hpp"
#include "app/fx_widgets.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"
#include "fx/fx_export.hpp"
#include "fx/presets.hpp"
#include "view/gl.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <utility>

namespace mason::editor {

using namespace fx_ui;
namespace omfx = fx::omfx;

namespace {
constexpr const char* kLibrary = "Open v1 Particle Library";
constexpr float kFrameAfter = 1.2f;  // seconds: then there are particles to bring into view
}  // namespace

std::string fx_ui::size_text(std::int64_t bytes) {
    constexpr std::int64_t mega = 1 << 20;
    return bytes >= mega ? std::format("{:.1f} MB", static_cast<double>(bytes) / static_cast<double>(mega)) : std::format("{:.0f} KB", static_cast<double>(bytes) / 1024);
}

// --- An open one ---

bool OpenFx::attempt(const std::function<void()>& what) {
    try {
        what();
        error.clear();
        check_choice();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

void OpenFx::check_choice() {
    if (!emitter(chosen)) chosen = system().emitters.front().name;
    for (std::set<std::string>* const names : {&muted, &soloed}) std::erase_if(*names, [&](const std::string& n) { return !emitter(n); });
}

bool OpenFx::silent(const std::string& name) const { return muted.contains(name) || (!soloed.empty() && !soloed.contains(name)); }

// --- Files ---

FxWorkspace::FxWorkspace(const Contributions& known, const GameTargets& targets, SaveFlow& saving, FileDialog& dialog, std::function<fs::path()> folder)
    : saving_(saving), dialog_(dialog), folder_(folder), export_(known, targets, dialog, std::move(folder)) {}

FxWorkspace::~FxWorkspace() {
    for (const auto& [name, t] : thumbnails_) {
        if (t.texture) glDeleteTextures(1, &t.texture);
    }
}

std::shared_ptr<OpenFx> FxWorkspace::shared(const OpenFx& d) const {
    const auto it = std::ranges::find(documents_.all(), static_cast<const Document*>(&d), &std::shared_ptr<Document>::get);
    return it == documents_.all().end() ? nullptr : std::static_pointer_cast<OpenFx>(*it);
}

// The preview's switches and the look at it are as they were.
void FxWorkspace::add(std::shared_ptr<OpenFx> d) {
    OpenFx* const before = active();
    if (before) {
        d->player.playing = before->player.playing;
        d->player.loop = before->player.loop;
        d->player.speed = before->player.speed;
        d->player.wind = before->player.wind;
        d->player.set_floor(before->player.floor());
    }
    if (before && before->picture) {
        d->picture = std::make_unique<FxView>();
        d->picture->look = before->picture->look;
        d->picture->soft = before->picture->soft;
    }
    if (before && before->untouched()) documents_.close(before);
    documents_.add(std::move(d));
}

void FxWorkspace::ensure() {
    if (!active()) create(kFirstPreset);
}

void FxWorkspace::create(const std::string& preset) {
    auto d = std::make_shared<OpenFx>(fx::Presets::get().document(preset));
    d->preset = true;
    add(std::move(d));
}

bool FxWorkspace::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    std::string why;
    try {
        try {
            add(std::make_shared<OpenFx>(file));
        } catch (const fx::FxDocument::IsLibrary&) {
            library_ = fx::FxDocument::migrate(file);
            library_name_ = to_utf8(file.filename());
            ask_library_ = true;
        }
        return true;
    } catch (const std::exception& e) {
        why = e.what();
    }
    ensure();
    active()->error = "Could not open " + to_utf8(file.filename()) + ": " + why;
    if (error) *error = why;
    return false;
}

// Under a name made of the file's.
bool FxWorkspace::embed(OpenFx& d, const fs::path& file, std::string* name) {
    const std::string called = to_utf8(file.filename()), extension = lower(to_utf8(file.extension()));
    if (extension != ".png" && extension != ".omt") {
        d.error = "Only .png and .omt images can be embedded: " + called;
        return false;
    }
    const std::string free = fx::unique_name(to_utf8(file.stem()), [&](const std::string& n) {
        return std::ranges::find(d.content()->sprites, n, &omfx::EmbeddedSprite::name) != d.content()->sprites.end();
    });
    try {
        const auto bytes = read_file(file);
        if (!bytes) throw std::runtime_error("cannot be read");
        const std::span data = std::as_bytes(std::span(*bytes));
        d.embed_sprite(free, {data.begin(), data.end()});
    } catch (const std::exception& e) {
        d.error = "Could not embed " + called + ": " + e.what();
        return false;
    }
    d.check_choice();
    d.note = "Embedded '" + free + "'.";
    if (name) *name = free;
    return true;
}

void FxWorkspace::drop(const std::vector<fs::path>& files) {
    for (const fs::path& f : files) {
        if (lower(to_utf8(f.extension())) == fx::FxDocument::kExtension) {
            if (open_path) open_path(f);
        } else {
            ensure();
            embed(*active(), f);
        }
    }
}

void FxWorkspace::pick_picture(OpenFx& d, std::function<void(OpenFx&, const fs::path&)> chosen) {
    dialog_.open_file("Embed Picture", folder_(), {".png", ".omt"}, [open = std::weak_ptr(shared(d)), chosen = std::move(chosen)](const fs::path& p) {
        if (const auto still = open.lock()) chosen(*still, p);
    });
}

void FxWorkspace::export_active() {
    const OpenFx* const d = active();
    if (!d) return;
    fx::ExportSource source = fx::export_source(*d->content(), d->folder());
    std::vector<std::string> notes{std::format("Exports the FX system '{}' ({} emitter(s)).", d->id(), d->system().emitters.size())};
    if (!source.missing.empty()) {
        std::string names;
        for (const std::string& n : source.missing) names += (names.empty() ? "" : ", ") + n;
        notes.push_back("Sprite files not found, exported as names the game must provide: " + names);
    }
    export_.show(std::move(source.document), std::move(notes));
}

// --- Layout ---

void FxWorkspace::build_layout(ImGuiID dock, ImVec2 size) {
    ImGuiID middle = dock, left_below = 0;
    ImGuiID left = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Left, 0.27f, nullptr, &middle);
    const ImGuiID right = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Right, 0.36f, nullptr, &middle);
    left = ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.48f, nullptr, &left_below);
    // The Java editor counts the rows above the panels in here, too, and the preview has what remains.
    const float graph = 0.4f * (size.y + points(66)) / std::max(1.f, size.y);
    const ImGuiID below = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Down, std::min(graph, 0.6f), nullptr, &middle);
    ImGui::DockBuilderDockWindow(kSystem, left);
    Workspaces::dock_tabs(left_below, {kParameters, kSprites});
    ImGui::DockBuilderDockWindow(kPreview, middle);
    ImGui::DockBuilderDockWindow(kGraph, below);
    ImGui::DockBuilderDockWindow(kStack, right);
    Workspaces::show_first(left_below, kParameters);
}

std::vector<JavaPanel> FxWorkspace::java_panels() const {
    return {{"FX Preview", kPreview}, {"FX System", kSystem}, {"Emitter Stack", kStack}, {"FX Graph", kGraph}, {"FX Parameters", kParameters}, {"FX Sprites", kSprites}};
}

void FxWorkspace::draw_toolbar() {
    draw_document_tabs(documents_, saving_);
    ensure();
    ImGui::SetNextItemWidth(points(110));
    std::string made;
    if (ImGui::BeginCombo("##new", "New")) {
        for (const std::string& preset : fx::Presets::get().names()) {
            if (ImGui::Selectable(preset.c_str())) made = preset;
        }
        ImGui::EndCombo();
    }
    tip("Start a new FX document from a preset system or effect");
    if (!made.empty()) create(made);
    const OpenFx& d = *active();
    ImGui::SameLine();
    DocumentHeader header(&d, header_actions);
    header.files();
    header.history();
    header.divide();
    if (header.button("Export FX...", "Export the FX system: .omfx v2, or a game's own format (deploys into the game)")) export_active();
    header.reset_layout();
    header.about(header_text(d, d.id()));
}

void FxWorkspace::draw_panels(float seconds, bool shown) {
    if (!shown) return;
    const bool first = std::exchange(shown_in_, ImGui::GetFrameCount()) != ImGui::GetFrameCount() - 1;
    ensure();
    const auto keep = shared(*active());  // whatever a panel does
    OpenFx& d = *keep;
    d.check_choice();  // undo and redo go past it
    const auto panel = [&](const char* name, const std::function<void()>& draw, ImGuiWindowFlags flags = 0) {
        if (ImGui::Begin(name, nullptr, flags)) {
            ImGui::PushID(&d);
            draw();
            ImGui::PopID();
        }
        ImGui::End();
    };
    constexpr ImGuiWindowFlags picture = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    panel(kSystem, [&] { draw_messages(d), draw_system(d); });
    panel(kPreview, [&] { draw_preview(d, seconds); }, picture);
    panel(kStack, [&] { draw_stack(d); });
    panel(kGraph, [&] { draw_graph(d); }, picture);
    panel(kParameters, [&] { draw_parameters(d); });
    panel(kSprites, [&] { draw_sprites(d); });
    if (!ImGui::IsAnyItemActive()) d.seal();  // whatever was dragged was let go
    if (first) ImGui::SetWindowFocus(kPreview);
    export_.draw();
    draw_library();
}

void FxWorkspace::draw_messages(OpenFx& d) {
    for (const auto& [text, color, button] : {std::tuple{&d.error, kRefused, "ok##err"}, std::tuple{&d.note, kNote, "ok##note"}}) {
        if (text->empty()) continue;
        ImGui::TextColored(color, "%s", text->c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(button)) text->clear();
    }
}

// Of a version 1 file: each of its effects is a document of its own.
void FxWorkspace::draw_library() {
    if (std::exchange(ask_library_, false)) ImGui::OpenPopup(kLibrary);
    if (!begin_dialog(kLibrary, 420)) return;
    ImGui::TextWrapped("%s is a v1 particle library. Each of its effects becomes an FX document of its own: pick one to open (save it as a new .omfx).", library_name_.c_str());
    for (const std::string& w : library_.warnings) ImGui::TextColored(kNote, "%s", w.c_str());
    for (omfx::Document& each : library_.documents) {
        if (!ImGui::Selectable(each.system.name.c_str())) continue;
        auto d = std::make_shared<OpenFx>(std::move(each));
        d->note = "Migrated '" + d->id() + "' from the v1 library " + library_name_ + ". Save it as a new .omfx (the library is left as it is).";
        add(std::move(d));
        library_ = {};
        ImGui::CloseCurrentPopup();
        break;
    }
    DialogButtons buttons;
    if (buttons.cancel()) {
        library_ = {};
        ImGui::CloseCurrentPopup();
    }
    end_dialog();
}

// --- The preview ---

void FxWorkspace::draw_preview(OpenFx& d, float seconds) {
    if (!d.picture && d.no_picture.empty()) {
        try {
            d.picture = std::make_unique<FxView>();
        } catch (const std::exception& e) {
            d.no_picture = e.what();
        }
    }
    if (!d.picture) return ImGui::TextWrapped("Preview unavailable: %s", d.no_picture.c_str());

    const ImVec2 room = ImGui::GetContentRegionAvail(), at = ImGui::GetCursorScreenPos();
    const ImVec2 size{std::max(room.x, 1.f), std::max(points(120), room.y - (ImGui::GetFrameHeightWithSpacing() * 2 + points(6)))};
    try {
        d.picture->use_sprites(d.content(), d.folder(), std::exchange(d.reload, false));
    } catch (const std::exception& e) {
        d.error = std::string("Sprites: ") + e.what();
    }
    try {
        if (d.player.show(d.content(), d.muted, d.soloed)) d.frame_in = kFrameAfter;
        const float stepped = d.player.step(seconds);
        if (d.frame_in > 0 && (d.frame_in -= stepped) <= 0) {
            if (const auto box = d.player.bounds()) d.picture->frame(*box);
        }
        // A viewport only knows its own scale when panels may leave the main window.
        const float own = ImGui::GetWindowViewport()->FramebufferScale.x, scale = own > 0 ? own : ImGui::GetIO().DisplayFramebufferScale.x;
        d.picture->render(d.player, static_cast<int>(size.x * scale), static_cast<int>(size.y * scale));
    } catch (const std::exception& e) {
        d.error = std::string("Preview: ") + e.what();
    }
    ImGui::Image(static_cast<ImTextureID>(d.picture->texture()), size, {0, 1}, {1, 0});  // GL's rows go upwards
    // On top of it something that takes the mouse, so that a drag turns the camera and not the panel.
    ImGui::SetCursorScreenPos(at);
    ImGui::InvisibleButton("##orbit", size);
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) d.picture->orbit(io.MouseDelta.x, io.MouseDelta.y);
    if (io.MouseWheel != 0 && (ImGui::IsItemHovered() || ImGui::IsItemActive())) d.picture->zoom(io.MouseWheel);
    draw_controls(d);
}

void FxWorkspace::draw_controls(OpenFx& d) {
    fx::Player& p = d.player;
    if (ImGui::Button(p.playing ? "Pause" : "Play")) p.playing = !p.playing;
    ImGui::SameLine();
    if (ImGui::Button("Restart")) p.restart();
    ImGui::SameLine();
    if (ImGui::Button("Frame")) {
        if (const auto box = p.bounds()) d.picture->frame(*box);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &p.loop);
    tip("Replay the system when it ends");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(90));
    ImGui::SliderFloat("speed", &p.speed, 0.05f, 2, "%.2fx");
    ImGui::SameLine();
    if (bool floor = p.floor(); ImGui::Checkbox("Floor", &floor)) p.set_floor(floor);
    ImGui::SameLine();
    ImGui::Checkbox("Soft", &d.picture->soft);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(90));
    ImGui::SliderFloat("wind", &p.wind, -5, 5, "%.1f");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reload images")) d.reload = true;
    const mfx_system_info now = p.info();
    const mfx_renderer_info drawn = d.picture->stats();
    ImGui::TextDisabled("t %.2fs   live %d   drawn %d   draws %d   dropped %lld   gpu %s   heap %s", p.time(), now.live, drawn.drawn, drawn.draw_calls,
                        static_cast<long long>(now.dropped), size_text(d.picture->gpu_bytes()).c_str(), size_text(now.memory_bytes).c_str());
}

}  // namespace mason::editor
