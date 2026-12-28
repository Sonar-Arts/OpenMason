#include "app/hub.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "core/desktop.hpp"
#include "core/embedded.hpp"
#include "omformat/image.hpp"
#include "view/gl.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace mason::editor {

namespace {
std::string folder_name(const fs::path& project) {
    const fs::path folder = project.parent_path();
    return to_utf8(folder.filename().empty() ? folder : folder.filename());
}

void centered(const char* text, bool dim = false) {
    const float left = ImGui::GetCursorStartPos().x;
    const float width = std::max(0.f, ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - left);
    const float text_width = ImGui::CalcTextSize(text).x;
    ImGui::SetCursorPosX(left + std::max(0.f, (width - text_width) * 0.5f));
    if (dim) ImGui::TextDisabled("%s", text);
    else ImGui::TextUnformatted(text);
}

void space(float height) { ImGui::Dummy({0, points(height)}); }

void divide() {
    space(4);
    ImGui::Separator();
    space(4);
}

void field_label(const char* text) {
    space(2);
    ImGui::TextDisabled("%s", text);
}

void label_value(const std::string& label, const std::string& value) {
    ImGui::TextDisabled("%s:", label.c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted(value.c_str());
}

const ProjectTemplate* default_template(const Contributions& known) {
    if (const ProjectTemplate* t = known.templates.find("blank")) return t;
    const std::vector<const ProjectTemplate*> all = known.templates.all();
    return all.empty() ? nullptr : all.front();
}

std::string target_label(const Contributions& known, const std::string& id) {
    if (id.empty()) return "None (project only)";
    if (const GameTarget* target = known.targets.find(id)) return target->name;
    return id + " (not installed)";
}

int columns_for(float available, float minimum, float gap) {
    return std::max(1, static_cast<int>((available + gap) / (minimum + gap)));
}

float grid_card_width(float available, int columns, float minimum, float gap) {
    const float width = (available - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    return std::max(minimum, width);
}

void show_folder_of(const fs::path& project, std::string& error) {
    if (!show_folder(project.parent_path())) error = "The folder could not be opened.";
}
}  // namespace

Hub::~Hub() {
    if (logo_) glDeleteTextures(1, &logo_);
}

void Hub::draw() {
    now_ = timestamp_now();
    const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
                        !ImGui::IsAnyItemActive();
    if (escape && about_ != About::nothing) show(About::nothing);

    ImGui::BeginChild("##hub", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float side_width = points(230), gap = points(10);
    const float page_width = std::max(0.f, available.x - side_width - gap);

    ImGui::BeginChild("##hub-side", {side_width, available.y}, ImGuiChildFlags_Borders);
    draw_sidebar();
    ImGui::EndChild();
    ImGui::SameLine(0, gap);
    ImGui::BeginChild("##hub-page", {page_width, available.y}, ImGuiChildFlags_Borders);
    if (page_ == Page::home) draw_home();
    else draw_learn();
    ImGui::EndChild();

    ImGui::SetCursorScreenPos(origin);
    draw_panel();
    if (std::exchange(ask_menu_, false)) ImGui::OpenPopup("##project-menu");
    draw_project_menu();
    draw_name_dialogs();
    dialog_.draw();
    ImGui::EndChild();
}

void Hub::draw_sidebar() {
    const float top = ImGui::GetCursorScreenPos().y;
    const float height = ImGui::GetContentRegionAvail().y;
    const float logo_size = points(84);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (ImGui::GetContentRegionAvail().x - logo_size) * 0.5f));
    draw_logo(logo_size);
    space(8);
    ImGui::PushFont(medium_font(), 0);
    centered("Open Mason");
    ImGui::PopFont();
    centered("Project Hub", true);
    space(8);

    const float width = ImGui::GetContentRegionAvail().x;
    if (primary_button("New Project...", {width, points(34)})) new_project();
    if (ImGui::Button("Open Project...", {width, points(34)})) {
        dialog_.open_file("Open Project", projects_.base(), {std::string(kProjectExtension)}, [this](const fs::path& p) { actions_.open(p); });
    }
    space(8);
    small_heading("Navigation");
    if (nav_row("Home", page_ == Page::home)) {
        page_ = Page::home;
        show(About::nothing);
    }
    if (nav_row("Learn", page_ == Page::learn)) {
        page_ = Page::learn;
        show(About::nothing);
    }

    const float upper_end = ImGui::GetCursorScreenPos().y;
    const float bottom = top + height;
    const float lower_height = points(18) + points(38) * 2 + points(34) + ImGui::GetStyle().ItemSpacing.y * 4;
    if (bottom - upper_end >= lower_height + points(12)) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos({at.x, bottom - lower_height});
    } else {
        space(12);
    }
    small_heading("Projects Folder");
    if (value_row("##folder", to_utf8(projects_.base()), "Change")) {
        dialog_.choose_folder("Projects Folder", projects_.base(), [this](const fs::path& p) { actions_.change_folder(p); });
    }
    if (nav_row("Preferences", false)) actions_.preferences();
    const float continue_width = ImGui::GetContentRegionAvail().x;
    if (ImGui::Button("Continue Without Project", {continue_width, points(34)})) actions_.without_project();
}

void Hub::draw_home() {
    if (!error_.empty()) toned_text(Tone::error, error_);
    ImGui::SetNextItemWidth(std::max(0.f, ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##search", "Search projects and templates", &search_);
    space(12);
    if (ImGui::BeginChild("##hub-body", {0, 0}, ImGuiChildFlags_None)) {
        draw_templates();
        space(16);
        draw_projects();
        if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            show(About::nothing);
        }
    }
    ImGui::EndChild();
}

void Hub::draw_templates() {
    small_heading("Templates");
    const std::string wanted = lower(search_);
    std::vector<const ProjectTemplate*> templates = known_.templates.all();
    std::erase_if(templates, [&](const ProjectTemplate* t) {
        return !lower(t->name).contains(wanted) && !lower(t->description).contains(wanted);
    });
    if (templates.empty()) {
        hint("No templates match your search");
        return;
    }

    const float gap = points(12), minimum = points(200), height = points(122);
    const float available = ImGui::GetContentRegionAvail().x;
    const int columns = columns_for(available, minimum, gap);
    const float width = grid_card_width(available, columns, minimum, gap);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, gap});
    for (std::size_t i = 0; i < templates.size(); ++i) {
        if (i % static_cast<std::size_t>(columns) != 0) ImGui::SameLine();
        const ProjectTemplate* t = templates[i];
        CardText text;
        text.title = t->name;
        text.text = t->description;
        text.note = t->category;
        const std::string id = "template:" + t->id;
        const bool selected = panel_open_ && about_ == About::a_template && template_ == t->id;
        const CardUse use = card(id.c_str(), {width, height}, text, selected);
        if (!use.clicked) continue;
        if (selected) show(About::nothing);
        else show_template(*t);
    }
    ImGui::PopStyleVar();
}

void Hub::draw_projects() {
    const std::vector<ProjectEntry> entries = projects_.search(search_);
    if (entries.empty()) {
        space(8);
        if (search_.empty()) {
            centered("No projects yet", true);
            space(4);
            centered("Create a project to get started", true);
        } else {
            centered("No projects match your search", true);
        }
        return;
    }

    const float start = ImGui::GetCursorPosX();
    const float available = ImGui::GetContentRegionAvail().x;
    const std::string heading = "PROJECTS (" + std::to_string(entries.size()) + ")";
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(heading.c_str());
    ImGui::SameLine();
    const float title_end = ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x;
    const float frame_width = ImGui::GetStyle().FramePadding.x * 2;
    const float group_width = ImGui::CalcTextSize("Grid").x + ImGui::CalcTextSize("List").x + frame_width * 2 +
                              ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(std::max(title_end + ImGui::GetStyle().ItemSpacing.x, start + available - group_width));
    const auto toggle = [&](const char* label, bool active, bool list) {
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
        const bool pressed = ImGui::SmallButton(label);
        if (active) ImGui::PopStyleColor();
        if (pressed) as_list_ = list;
    };
    toggle("Grid", !as_list_, false);
    ImGui::SameLine();
    toggle("List", as_list_, true);
    ImGui::Separator();

    const auto text_for = [&](const ProjectEntry& e, bool grid) {
        CardText text;
        text.title = e.name;
        const std::string folder = folder_name(e.path), file = to_utf8(e.path.filename());
        if (grid) {
            text.text = age(e, AgeStyle::brief) + "  -  " + folder;
            text.note = file;
        } else {
            text.text = folder + " - " + file;
            text.note = age(e, AgeStyle::brief);
        }
        text.badge = e.missing ? "Missing" : e.external ? "External" : "";
        text.faded = e.missing;
        return text;
    };
    const auto handle = [&](const ProjectEntry& source, CardUse use) {
        if (!use.clicked && !use.opened && !use.menu) return;
        const ProjectEntry e = source;
        const fs::path path = e.path;
        const bool chosen = about_ == About::a_project && project_ == path;
        const auto choose = [&] {
            project_ = path;
            template_.clear();
            show(About::a_project);
        };
        if (use.menu) {
            choose();
            ask_menu_ = true;  // from the window all of it is in
            return;
        }
        if (use.opened) {
            choose();
            if (!e.missing) actions_.open(path);
            return;
        }
        if (!use.clicked) return;
        if (chosen && panel_open_) show(About::nothing);
        else choose();
    };

    if (as_list_) {
        const float row_width = std::max(0.f, std::min(ImGui::GetContentRegionAvail().x, points(640)));
        const float row_height = points(56), gap = points(8);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ImGui::GetStyle().ItemSpacing.x, gap});
        ImGuiListClipper rows;
        rows.Begin(static_cast<int>(entries.size()), row_height + gap);
        while (rows.Step()) {
            for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
                const ProjectEntry& e = entries[static_cast<std::size_t>(i)];
                const std::string id = "project:" + to_utf8(e.path);
                const bool selected = panel_open_ && about_ == About::a_project && project_ == e.path;
                const CardUse use = list_row(id.c_str(), {row_width, row_height}, text_for(e, false), selected);
                help(to_utf8(e.path));
                handle(e, use);
            }
        }
        ImGui::PopStyleVar();
        return;
    }

    const float gap = points(12), minimum = points(210), height = points(104);
    const int columns = columns_for(ImGui::GetContentRegionAvail().x, minimum, gap);
    const float width = grid_card_width(ImGui::GetContentRegionAvail().x, columns, minimum, gap);
    const int row_count = (static_cast<int>(entries.size()) + columns - 1) / columns;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, gap});
    ImGuiListClipper rows;
    rows.Begin(row_count, height + gap);
    while (rows.Step()) {
        for (int row = rows.DisplayStart; row < rows.DisplayEnd; ++row) {
            const int first = row * columns;
            const int last = std::min(first + columns, static_cast<int>(entries.size()));
            for (int i = first; i < last; ++i) {
                if (i != first) ImGui::SameLine();
                const ProjectEntry& e = entries[static_cast<std::size_t>(i)];
                const std::string id = "project:" + to_utf8(e.path);
                const bool selected = panel_open_ && about_ == About::a_project && project_ == e.path;
                const CardUse use = card(id.c_str(), {width, height}, text_for(e, true), selected);
                help(to_utf8(e.path));
                handle(e, use);
            }
        }
    }
    ImGui::PopStyleVar();
}

void Hub::draw_learn() {
    space(40);
    centered("Learning Resources");
    space(8);
    centered("Documentation and tutorials are coming soon.", true);
}

void Hub::draw_panel() {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImGuiID animation_id = ImGui::GetID("##panel-out");
    if (about_ == About::nothing) {
        panel_open_ = false;
        ImGui::GetStateStorage()->SetFloat(animation_id, 0.f);
        ImGui::Dummy({0, 0});
        return;
    }

    const float out = std::clamp(eased(animation_id, panel_open_ ? 1.f : 0.f, 0.f), 0.f, 1.f);
    if (out <= 0.f) {
        // A new panel starts at zero; only a closing panel has finished.
        if (!panel_open_) {
            about_ = About::nothing;
            template_.clear();
            project_.clear();
            ImGui::GetStateStorage()->SetFloat(animation_id, 0.f);
        }
        ImGui::Dummy({0, 0});
        return;
    }

    std::optional<ProjectTemplate> template_copy;
    std::optional<ProjectEntry> project_copy;
    const auto gone = [&] {
        about_ = About::nothing;
        panel_open_ = false;
        template_.clear();
        project_.clear();
        ImGui::GetStateStorage()->SetFloat(animation_id, 0.f);
    };
    if (about_ == About::new_project || about_ == About::a_template) {
        const ProjectTemplate* t = about_ == About::new_project ? default_template(known_) : known_.templates.find(template_);
        if (!t) {
            gone();
            ImGui::Dummy({0, 0});
            return;
        }
        template_copy = *t;
    } else if (about_ == About::a_project) {
        const ProjectEntry* e = chosen_project();
        if (!e) {
            gone();
            ImGui::Dummy({0, 0});
            return;
        }
        project_copy = *e;
    }

    const float width = points(340), height = available.y;
    const float x = origin.x + available.x - width * out;
    const ImVec2 hub_end{origin.x + available.x, origin.y + available.y};
    ImGui::PushClipRect(origin, hub_end, true);
    const ImU32 transparent = ImGui::GetColorU32(ImVec4(0, 0, 0, 0));
    const ImU32 shadow = ImGui::GetColorU32(ImVec4(0, 0, 0, 0.22f));
    ImGui::GetWindowDrawList()->AddRectFilledMultiColor({x - points(12), origin.y}, {x, origin.y + height}, transparent, shadow,
                                                        shadow, transparent);
    ImVec4 background = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    background.w = 1;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::SetCursorScreenPos({x, origin.y});
    const bool content = ImGui::BeginChild("##hub-panel", {width, height}, ImGuiChildFlags_Borders);
    if (content) {
        ImGui::BeginDisabled(!panel_open_);
        if (about_ == About::new_project) {
            hero("New Project", "Blank");
            if (template_copy) draw_new_form(*template_copy);
            divide();
            hint("The project file is saved in that folder right away.");
        } else if (about_ == About::a_template && template_copy) {
            draw_template(*template_copy);
        } else if (about_ == About::a_project && project_copy) {
            draw_project(*project_copy);
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopClipRect();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({0, 0});
}

void Hub::draw_new_form(const ProjectTemplate& t) {
    if (!picked_folder_.empty()) folder_ = std::exchange(picked_folder_, {});
    field_label("Project Name");
    if (std::exchange(focus_name_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    const bool entered = ImGui::InputTextWithHint("##name", "My Project", &name_, ImGuiInputTextFlags_EnterReturnsTrue);

    field_label("Folder");
    const float browse_width = points(80);
    ImGui::SetNextItemWidth(std::max(0.f, ImGui::GetContentRegionAvail().x - browse_width - ImGui::GetStyle().ItemSpacing.x));
    ImGui::InputTextWithHint("##dir", "Choose a folder...", &folder_);
    ImGui::SameLine();
    if (ImGui::Button("Browse", {browse_width, 0})) {
        dialog_.choose_folder("Project Folder", from_utf8(folder_), [this](const fs::path& p) { picked_folder_ = to_utf8(p); });
    }
    ImGui::Checkbox("Create a folder for the project", &subfolder_);

    field_label("Game");
    const bool fixed = !t.target.empty();
    const std::string target_name = target_label(known_, target_);
    ImGui::BeginDisabled(fixed);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##game", target_name.c_str())) {
        if (ImGui::Selectable("None (project only)", target_.empty())) target_.clear();
        for (const GameTarget* target : known_.targets.all()) {
            const std::string label = target->name + "##" + target->id;
            if (ImGui::Selectable(label.c_str(), target_ == target->id)) target_ = target->id;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (fixed && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("This template builds on the game's assets, so it is for that game.");
    }

    const std::string safe = name_.find_first_not_of(' ') == std::string::npos ? "" : safe_file_name(name_);
    fs::path place = from_utf8(folder_);
    if (subfolder_ && !safe.empty()) place /= from_utf8(safe);
    const fs::path file = place / from_utf8(safe + std::string(kProjectExtension));
    std::error_code ec;
    const bool taken = !safe.empty() && fs::exists(file, ec);
    if (taken) toned_text(Tone::error, "There is a project of that name.");
    else hint(safe.empty() ? "Give it a name." : to_utf8(place));

    space(4);
    const bool ready = !safe.empty() && !taken && !folder_.empty();
    const float width = std::max(0.f, ImGui::GetContentRegionAvail().x);
    ImGui::BeginDisabled(!ready);
    const bool create = primary_button("Create Project", {width, points(36)});
    ImGui::EndDisabled();
    if (ready && (create || entered)) {
        const std::string create_name = name_;
        const fs::path create_folder = place;
        const ProjectTemplate create_template = t;
        const std::string create_target = target_;
        actions_.create(create_name, create_folder, create_template, create_target);
    }
}

void Hub::draw_template(const ProjectTemplate& t) {
    hero(t.name, t.category);
    draw_new_form(t);
    if (!t.facts.empty() || !t.description.empty()) divide();
    for (const auto& [what, value] : t.facts) label_value(what, value);
    if (!t.facts.empty() && !t.description.empty()) divide();
    if (!t.description.empty()) hint(t.description);
}

void Hub::draw_project(const ProjectEntry& e) {
    hero(e.name, e.missing ? "Missing" : e.external ? "External" : "");
    const float full_width = std::max(0.f, ImGui::GetContentRegionAvail().x);
    space(4);
    ImGui::BeginDisabled(e.missing);
    if (primary_button("Open Project", {full_width, points(36)})) {
        const fs::path path = e.path;
        actions_.open(path);
    }
    ImGui::EndDisabled();
    divide();
    label_value("Last Opened", age(e, AgeStyle::words));
    ImGui::TextDisabled("Location:");
    const std::string location = to_utf8(e.path);
    ImGui::TextWrapped("%s", location.c_str());
    if (!e.description.empty()) {
        divide();
        hint(e.description);
    }
    divide();

    const float half_width = std::max(0.f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f);
    ImGui::BeginDisabled(e.missing);
    if (ImGui::Button("Open Folder", {half_width, points(34)})) show_folder_of(e.path, error_);
    ImGui::SameLine();
    if (ImGui::Button("Rename...", {half_width, points(34)})) ask_rename(e);
    ImGui::EndDisabled();

    const float button_width = std::max(0.f, ImGui::GetContentRegionAvail().x);
    if ((e.external || e.missing) && ImGui::Button("Remove from List", {button_width, points(34)})) {
        const fs::path path = e.path;
        projects_.forget(path);
        show(About::nothing);
        return;
    }
    if (!e.missing && ImGui::Button("Delete...", {button_width, points(34)})) ask_delete(e);
}

void Hub::draw_project_menu() {
    if (!ImGui::BeginPopup("##project-menu")) return;
    const ProjectEntry* chosen = chosen_project();
    if (!chosen) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const ProjectEntry e = *chosen;
    if (ImGui::MenuItem("Open", nullptr, false, !e.missing)) {
        const fs::path path = e.path;
        actions_.open(path);
    }
    if (ImGui::MenuItem("Open Folder", nullptr, false, !e.missing)) show_folder_of(e.path, error_);
    ImGui::Separator();
    if (ImGui::MenuItem("Rename...", nullptr, false, !e.missing)) ask_rename(e);
    if ((e.external || e.missing) && ImGui::MenuItem("Remove from List")) {
        const fs::path path = e.path;
        projects_.forget(path);
        show(About::nothing);
    }
    if (!e.missing && ImGui::MenuItem("Delete...")) ask_delete(e);
    ImGui::EndPopup();
}

void Hub::draw_name_dialogs() {
    const float em = ImGui::GetFontSize();
    if (std::exchange(ask_rename_, false)) ImGui::OpenPopup("Rename Project");
    if (std::exchange(ask_delete_, false)) ImGui::OpenPopup("Delete Project");

    if (begin_dialog("Rename Project", 420)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(em * 22);
        ImGui::InputText("Name", &new_name_);
        if (!dialog_error_.empty()) toned_text(Tone::error, dialog_error_);
        const bool ready = new_name_.find_first_not_of(' ') != std::string::npos;
        ImGui::BeginDisabled(!ready);
        const bool rename = primary_button("Rename", {em * 8, 0});
        ImGui::EndDisabled();
        if (ready && (rename || dialog_confirmed())) {
            const fs::path old = project_;
            if (const auto now = projects_.rename(old, new_name_, &dialog_error_)) {
                project_ = *now;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || dialog_cancelled()) ImGui::CloseCurrentPopup();
        end_dialog();
    }

    if (begin_dialog("Delete Project", 460)) {
        const std::string path = to_utf8(project_);
        ImGui::TextWrapped("%s", path.c_str());
        hint("Deletes the project file. Models and textures beside it stay.");
        if (!dialog_error_.empty()) toned_text(Tone::error, dialog_error_);
        if (danger_button("Delete", {em * 8, 0})) {
            const fs::path old = project_;
            if (projects_.remove(old, &dialog_error_)) {
                project_.clear();
                template_.clear();
                about_ = About::nothing;
                panel_open_ = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || dialog_cancelled()) ImGui::CloseCurrentPopup();
        end_dialog();
    }
}

void Hub::draw_logo(float size) {
    if (!std::exchange(logo_tried_, true)) {
        const auto bytes = embedded_file("/icons/logo.png");
        if (!bytes) return;
        cenda::omformat::RgbaImage image;
        const auto input = std::as_bytes(std::span<const char>(bytes->data(), bytes->size()));
        if (!cenda::omformat::decode_image(input, image)) return;

        glGenTextures(1, &logo_);
        glBindTexture(GL_TEXTURE_2D, logo_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    if (logo_) ImGui::Image(static_cast<ImTextureID>(logo_), {size, size});
}

void Hub::show(About what) {
    if (what == About::nothing) {
        panel_open_ = false;
        return;
    }
    about_ = what;
    panel_open_ = true;
}

void Hub::show_template(const ProjectTemplate& t) {
    const bool form_open = about_ == About::new_project || about_ == About::a_template;
    page_ = Page::home;
    if (!form_open) {
        name_.clear();
        folder_ = to_utf8(projects_.base());
    }
    template_ = t.id;
    project_.clear();
    target_ = t.target;
    if (target_.empty()) {
        const auto targets = known_.targets.all();
        target_ = targets.empty() ? "" : targets.front()->id;
    }
    focus_name_ = false;
    show(About::a_template);
}

void Hub::ask_rename(const ProjectEntry& e) {
    project_ = e.path;
    new_name_ = e.name;
    dialog_error_.clear();
    ask_rename_ = true;
}

void Hub::ask_delete(const ProjectEntry& e) {
    project_ = e.path;
    new_name_ = e.name;
    dialog_error_.clear();
    ask_delete_ = true;
}

const ProjectEntry* Hub::chosen_project() {
    if (about_ != About::a_project || project_.empty()) return nullptr;
    const auto& entries = projects_.entries();
    const auto it = std::ranges::find(entries, project_, &ProjectEntry::path);
    return it == entries.end() ? nullptr : &*it;
}

std::string Hub::age(const ProjectEntry& e, AgeStyle style) const { return age_text(e.last_opened, now_, style); }

void Hub::appear() {
    about_ = About::nothing;
    panel_open_ = false;
    page_ = Page::home;
    name_.clear();
    new_name_.clear();
    template_.clear();
    project_.clear();
    focus_name_ = false;
    ask_menu_ = ask_rename_ = ask_delete_ = false;
    dialog_error_.clear();
    picked_folder_.clear();
}

void Hub::new_project() {
    page_ = Page::home;
    name_.clear();
    folder_ = to_utf8(projects_.base());
    project_.clear();
    const ProjectTemplate* t = default_template(known_);
    template_ = t ? t->id : "";
    target_ = t && !t->target.empty() ? t->target : "";
    if (target_.empty()) {
        const auto targets = known_.targets.all();
        target_ = targets.empty() ? "" : targets.front()->id;
    }
    focus_name_ = true;
    show(About::new_project);
}

}  // namespace mason::editor
