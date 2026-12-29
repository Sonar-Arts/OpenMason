#include "app/ui.hpp"

#include "app/cards.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"
#include "omformat/image.hpp"
#include "view/gl.hpp"

#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

// The backend's own table (imgui_impl_glfw.cpp); it is not in its header.
ImGuiKey ImGui_ImplGlfw_KeyToImGuiKey(int keycode, int scancode);

namespace mason::editor {

namespace {
constexpr float kFontSize = 16;
std::map<std::string, std::array<float, 3>, std::less<>> g_status;
bool g_status_light = false;  // they are for a light background

bool on_light() {
    const ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z > 0.5f;
}
ImFont *g_medium = nullptr, *g_bold = nullptr;

struct SizeSlot {
    std::string_view name;
    float ImGuiStyle::* one;
    ImVec2 ImGuiStyle::* two;
    float smallest;  // a border stays visible
    bool scales = true;
};
constexpr SizeSlot kSizes[] = {
    {"WindowRounding", &ImGuiStyle::WindowRounding, nullptr, 0},
    {"ChildRounding", &ImGuiStyle::ChildRounding, nullptr, 0},
    {"FrameRounding", &ImGuiStyle::FrameRounding, nullptr, 0},
    {"PopupRounding", &ImGuiStyle::PopupRounding, nullptr, 0},
    {"ScrollbarRounding", &ImGuiStyle::ScrollbarRounding, nullptr, 0},
    {"GrabRounding", &ImGuiStyle::GrabRounding, nullptr, 0},
    {"TabRounding", &ImGuiStyle::TabRounding, nullptr, 0},
    {"WindowBorderSize", &ImGuiStyle::WindowBorderSize, nullptr, 0.5f},
    {"ChildBorderSize", &ImGuiStyle::ChildBorderSize, nullptr, 0.5f},
    {"PopupBorderSize", &ImGuiStyle::PopupBorderSize, nullptr, 0.5f},
    {"FrameBorderSize", &ImGuiStyle::FrameBorderSize, nullptr, 0},
    {"ScrollbarSize", &ImGuiStyle::ScrollbarSize, nullptr, 1},
    {"GrabMinSize", &ImGuiStyle::GrabMinSize, nullptr, 1},
    {"IndentSpacing", &ImGuiStyle::IndentSpacing, nullptr, 0},
    {"WindowPadding", nullptr, &ImGuiStyle::WindowPadding, 0},
    {"FramePadding", nullptr, &ImGuiStyle::FramePadding, 0},
    {"ItemSpacing", nullptr, &ImGuiStyle::ItemSpacing, 0},
    {"ItemInnerSpacing", nullptr, &ImGuiStyle::ItemInnerSpacing, 0},
    {"CellPadding", nullptr, &ImGuiStyle::CellPadding, 0},
    {"ButtonTextAlign", nullptr, &ImGuiStyle::ButtonTextAlign, 0, false},
    {"WindowTitleAlign", nullptr, &ImGuiStyle::WindowTitleAlign, 0, false},
};

// The window manager keeps a tall panel on the screen instead of where it was dropped. ImGui's backend ignores what it says of
// that during the drag, and would look for the panel's clicks where the panel is not. So once the drag is over, the window's own
// place counts.
void take_places_from_desktop() {
    ImGuiContext& g = *GImGui;
    if (glfwGetPlatform() != GLFW_PLATFORM_X11 || g.MovingWindow || ImGui::IsAnyMouseDown()) return;
    for (int i = 1; i < g.Viewports.Size; ++i) {
        ImGuiViewportP* v = g.Viewports[i];
        if (!v->PlatformWindowCreated || !v->Window || (v->Flags & ImGuiViewportFlags_IsMinimized)) continue;
        if (v->Window->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup)) continue;  // ImGui places these each frame
        int x = 0, y = 0;
        glfwGetWindowPos(static_cast<GLFWwindow*>(v->PlatformHandle), &x, &y);
        if (x != static_cast<int>(v->Pos.x) || y != static_cast<int>(v->Pos.y)) v->PlatformRequestMove = true;
    }
}
}  // namespace

Ui::Ui(GLFWwindow* window, const fs::path& ini) : window_(window), ini_(to_utf8(ini)) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = ini_.empty() ? nullptr : ini_.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImFontConfig font;
    font.FontDataOwnedByAtlas = false;
    const auto add = [&](std::string_view name) {
        const auto ttf = *embedded_file(name);
        return io.Fonts->AddFontFromMemoryTTF(const_cast<char*>(ttf.data()), static_cast<int>(ttf.size()), kFontSize, &font);
    };
    io.FontDefault = add("/fonts/JetBrainsMono-Regular.ttf");
    g_medium = add("/fonts/JetBrainsMono-Medium.ttf");
    g_bold = add("/fonts/JetBrainsMono-Bold.ttf");
    if (!window_) {
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        return;
    }
    if (glfwGetPlatform() != GLFW_PLATFORM_NULL) io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    // A panel outside the main window keeps ImGui's own title bar and no other (ConfigViewportsNoDecoration stays on, as in the
    // Java editor): a window the window manager moves cannot be docked again.
    ImGui_ImplGlfw_InitForOpenGL(window_, true);
    ImGui_ImplGlfw_SetCallbacksChainForAllWindows(true);  // KeyTap hears of keys in panels outside the main window, too
    ImGui_ImplOpenGL3_Init("#version 330 core");
}

Ui::~Ui() {
    if (window_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
    }
    ImGui::DestroyContext();
}

void Ui::begin_frame() {
    if (window_) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
    }
    ImGui::NewFrame();
}

void Ui::end_frame() {
    ImGui::Render();
    if (!window_) return;
    int width = 0, height = 0;
    glfwGetFramebufferSize(window_, &width, &height);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    const ImVec4 back = ImGui::GetStyle().Colors[ImGuiCol_DockingEmptyBg];
    glClearColor(back.x, back.y, back.z, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
        glfwMakeContextCurrent(window_);
        take_places_from_desktop();
    }
}

void follow_display_scale(bool follow) {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigDpiScaleFonts = io.ConfigDpiScaleViewports = follow;
    if (!follow) ImGui::GetStyle().FontScaleDpi = 1;  // else ImGui sets it each frame
}

void apply_theme(const Theme& theme, Density density) {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    style.FontScaleDpi = ImGui::GetStyle().FontScaleDpi;
    style.FontSizeBase = ImGui::GetStyle().FontSizeBase;
    const auto set = [&](std::string_view name) {
        for (int c = 0; c < ImGuiCol_COUNT; ++c) {
            if (name == ImGui::GetStyleColorName(c)) return &style.Colors[c];
        }
        return static_cast<ImVec4*>(nullptr);
    };
    for (const auto& [name, c] : theme.colors) {
        if (ImVec4* slot = set(name)) *slot = {c[0], c[1], c[2], c[3]};
        else log_warning("Theme {}: there is no colour {}", theme.id, name);
    }
    // Newer than the Java editor's ImGui, where a box looks the same with its mark and without.
    if (!theme.colors.contains("CheckboxSelectedBg")) style.Colors[ImGuiCol_CheckboxSelectedBg] = style.Colors[ImGuiCol_FrameBg];
    if (!theme.colors.contains("DockingPreview")) {
        style.Colors[ImGuiCol_DockingPreview] = style.Colors[ImGuiCol_HeaderActive];
        style.Colors[ImGuiCol_DockingPreview].w = 0.3f;
    }
    if (!theme.colors.contains("DockingEmptyBg")) {
        const ImVec4 b = style.Colors[ImGuiCol_WindowBg];
        style.Colors[ImGuiCol_DockingEmptyBg] = {b.x * 0.88f, b.y * 0.88f, b.z * 0.88f, 1};
    }
    const float scale = kDensities[static_cast<int>(density)].scale;
    style.FontScaleMain = scale;  // a density is a size of everything, of letters too
    for (const auto& [name, v] : theme.sizes) {
        const auto slot = std::ranges::find(kSizes, name, &SizeSlot::name);
        if (slot == std::end(kSizes) || (slot->two && v.size() != 2)) {
            log_warning("Theme {}: size {} is not known or has not {} numbers", theme.id, name, slot != std::end(kSizes) ? 2 : 1);
            continue;
        }
        const float s = slot->scales ? scale : 1.f;
        if (slot->two) style.*slot->two = {v[0] * s, v[1] * s};
        else style.*slot->one = v[0] == 0 ? 0 : std::max(v[0] * s, slot->smallest);
    }
    g_status = {theme.status.begin(), theme.status.end()};
    g_status_light = on_light();
    ImGui::GetStyle() = style;
}

unsigned load_icon(std::string_view name) {
    const auto bytes = embedded_file(name);
    cenda::omformat::RgbaImage image;
    if (!bytes || !cenda::omformat::decode_image(std::as_bytes(std::span<const char>(bytes->data(), bytes->size())), image)) return 0;
    unsigned texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

ImFont* medium_font() { return g_medium; }
ImFont* bold_font() { return g_bold; }

ImVec4 tone(Tone t) {
    constexpr std::string_view names[] = {"error", "warning", "success", "danger"};
    // Where a workspace is darker or lighter than its theme, the theme's own would not be readable.
    constexpr ImVec4 kOnDark[] = {{1, 0.4f, 0.4f, 1}, {1, 0.75f, 0.3f, 1}, {0.4f, 0.9f, 0.4f, 1}, {0.66f, 0.22f, 0.22f, 1}};
    constexpr ImVec4 kOnLight[] = {{0.72f, 0.1f, 0.1f, 1}, {0.62f, 0.38f, 0, 1}, {0.08f, 0.48f, 0.14f, 1}, {0.78f, 0.2f, 0.2f, 1}};
    const bool light = on_light();
    const auto it = g_status.find(names[static_cast<int>(t)]);
    if (it == g_status.end() || light != g_status_light) return (light ? kOnLight : kOnDark)[static_cast<int>(t)];
    return {it->second[0], it->second[1], it->second[2], 1};
}

void section(const char* title) {
    ImGui::Spacing();
    ImGui::SeparatorText(title);
}

void toned_text(Tone t, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, tone(t));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

void hint(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

void help(const std::string& text) {
    if (text.empty() || !ImGui::BeginItemTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

namespace {
// White or near black, whichever reads better on it.
ImVec4 letters_on(ImVec4 fill) {
    const auto linear = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
    const auto luminance = [&](ImVec4 c) { return 0.2126f * linear(c.x) + 0.7152f * linear(c.y) + 0.0722f * linear(c.z); };
    constexpr ImVec4 dark{21 / 255.f, 23 / 255.f, 27 / 255.f, 1};
    const float under = luminance(fill) + 0.05f;
    return under / (luminance(dark) + 0.05f) > 1.05f / under ? dark : ImVec4(1, 1, 1, 1);
}
bool toned_button(const char* label, ImVec2 size, ImVec4 fill) {
    const auto lighter = [&](float f) { return ImVec4(fill.x + (1 - fill.x) * f, fill.y + (1 - fill.y) * f, fill.z + (1 - fill.z) * f, 1); };
    return filled_button(label, size, fill, lighter(0.12f), lighter(0.2f));
}
}  // namespace

bool filled_button(const char* label, ImVec2 size, ImVec4 rest, ImVec4 hovered, ImVec4 held) {
    ImGui::PushStyleColor(ImGuiCol_Button, rest);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, held);
    ImGui::PushStyleColor(ImGuiCol_Text, letters_on(rest));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool primary_button(const char* label, ImVec2 size) {
    ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    accent.w = 1;
    return toned_button(label, size, accent);
}
bool danger_button(const char* label, ImVec2 size) { return toned_button(label, size, tone(Tone::danger)); }
bool success_button(const char* label, ImVec2 size) { return toned_button(label, size, tone(Tone::success)); }

bool begin_dialog(const char* title, float width) {
    const ImGuiViewport* v = ImGui::GetWindowViewport();
    ImGui::SetNextWindowPos({v->GetCenter().x, v->GetCenter().y}, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({points(width), 0}, {10000, 10000});
    return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
}
void end_dialog() { ImGui::EndPopup(); }

namespace {
// Not while a list it opened has the keys.
bool dialog_in_front() { return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy); }
}  // namespace

bool dialog_confirmed(bool while_typing) {
    if (!dialog_in_front() || ImGui::IsWindowAppearing() || (!while_typing && ImGui::GetIO().WantTextInput)) return false;
    return ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
}
bool dialog_cancelled() { return dialog_in_front() && ImGui::IsKeyPressed(ImGuiKey_Escape, false); }

DialogButtons::DialogButtons() {
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
}

ImVec2 DialogButtons::next(const char* label) {
    if (!std::exchange(first_, false)) ImGui::SameLine();
    return {std::max(points(110), ImGui::CalcTextSize(label, nullptr, true).x + points(32)), points(26)};
}

bool DialogButtons::primary(const char* label, bool enabled, Enter enter) {
    const ImVec2 size = next(label);
    ImGui::BeginDisabled(!enabled);
    const bool pressed = primary_button(label, size);
    ImGui::EndDisabled();
    return enabled && (pressed || (enter != Enter::off && dialog_confirmed(enter == Enter::while_typing)));
}

bool DialogButtons::danger(const char* label, bool enabled, Enter enter) {
    const ImVec2 size = next(label);
    ImGui::BeginDisabled(!enabled);
    const bool pressed = danger_button(label, size);
    ImGui::EndDisabled();
    return enabled && (pressed || (enter != Enter::off && dialog_confirmed(enter == Enter::while_typing)));
}

bool DialogButtons::plain(const char* label) { return ImGui::Button(label, next(label)); }
bool DialogButtons::cancel(const char* label) { return ImGui::Button(label, next(label)) || dialog_cancelled(); }
bool DialogButtons::close() { return cancel("Close") || dialog_confirmed(); }

RightClickGuard::RightClickGuard() {
    ImGuiIO& io = ImGui::GetIO();
    clicked_ = io.MouseClicked[1];
    released_ = io.MouseReleased[1];
    hidden_ = io.MouseDownDuration[1] == 0;  // what "just pressed" is read from
    io.MouseClicked[1] = io.MouseReleased[1] = false;
    if (hidden_) io.MouseDownDuration[1] = 1;
}

RightClickGuard::~RightClickGuard() {
    ImGuiIO& io = ImGui::GetIO();
    io.MouseClicked[1] = clicked_;
    io.MouseReleased[1] = released_;
    if (hidden_) io.MouseDownDuration[1] = 0;
}

void RightClickGuard::menu(const char* popup) const {
    if (released_ && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) ImGui::OpenPopup(popup);
}

KeyChord pressed_key() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return {};
    for (int code = GLFW_KEY_SPACE; code <= GLFW_KEY_LAST; ++code) {
        const ImGuiKey key = ImGui_ImplGlfw_KeyToImGuiKey(code, 0);
        const KeyChord chord{code, io.KeyCtrl, io.KeyShift, io.KeyAlt};
        if (key != ImGuiKey_None && chord.bindable() && ImGui::IsKeyPressed(key, false)) return chord;
    }
    return {};
}

}  // namespace mason::editor
