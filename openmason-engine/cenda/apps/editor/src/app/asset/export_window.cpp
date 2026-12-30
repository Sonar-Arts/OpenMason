#include "app/asset/export_window.hpp"

#include "app/asset/tab_widgets.hpp"
#include "app/panel_rows.hpp"
#include "asset/container.hpp"
#include "core/log.hpp"

#include <algorithm>
#include <utility>

namespace mason::editor::assetui {

using asset::AssetExport;

namespace {
std::string name_of(const std::string& path) { return to_utf8(from_utf8(path).filename()); }
}  // namespace

ExportWindow::ExportWindow(const AssetContainer& c, Services& services)
    : container_(c), services_(services), picker_(services.objects, services.objects.recents, services.icons), ids_(services.objects),
      form_(c.id, picker_, ids_, services.icons), tabs_(tabs_of(c, *services.forms, true)) {}

void ExportWindow::show(bool model, const fs::path& source, const std::string& name) {
    export_ = AssetExport::of(container_, model, to_utf8(source), name_of(name), services_.targets.active(), *services_.forms);
    ++opened_;
    subtype_.reset();
    picker_.forget();
    ids_.forget();
    selected_ = 0;
    message_.clear();
    center_ = true;
}

void ExportWindow::show_tab(std::string_view title) {
    const auto it = std::ranges::find(tabs_, title, &AssetTab::title);
    if (it != tabs_.end()) selected_ = static_cast<std::size_t>(it - tabs_.begin());
}

void ExportWindow::draw() {
    if (!export_) return in_front_.reset();
    if (std::exchange(focus_, false)) ImGui::SetNextWindowFocus();
    // One page needs less room.
    const bool pages = tabs_.size() > 1;
    const ImVec2 size{points(pages ? 720.f : 620.f), points(pages ? 640.f : 520.f)};
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
    if (std::exchange(center_, false)) {
        const ImGuiViewport* const v = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({v->Pos.x + (v->Size.x - size.x) * 0.5f, v->Pos.y + (v->Size.y - size.y) * 0.5f}, ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
    }
    const std::string source = export_->source.empty() ? "" : name_of(export_->source), kind = export_->model ? "Model" : "Texture";
    const std::string title = "Export " + container_.name + (source.empty() ? "" : " - " + source) + "###" + container_.id + "_export";
    bool open = true;
    BarUse use = BarUse::none;
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse)) {
        if (in_front_.update()) focus_ = true;
        const std::string ending = export_->model ? ".OMO" : ".OMT";
        const ExportBar bar{export_->possible(), source.empty() ? kind + " not saved as " + ending : kind + ": " + source, "Save the " + lower(kind) + " as " + ending + " first"};
        use = draw_bar(bar, pages ? titles_of(tabs_) : std::vector<std::string>(), selected_);
        gap(6);
        draw_tab(tabs_[std::min(selected_, tabs_.size() - 1)]);
        if (!message_.empty()) gap(8), error_line(message_);
        if (use == BarUse::write) write();
        picker_.draw();
        ids_.draw();
    }
    ImGui::End();
    if (use == BarUse::cancel || !open) close();
}

void ExportWindow::draw_tab(const AssetTab& tab) {
    const NumbersAsTyped live;
    using asset::Problem;
    if (tab.section) draw_section_tab(*tab.section);
    else if (tab.key == Problem::kMetadata) draw_metadata();
    else if (tab.key == Problem::kStates) draw_states();
    else if (tab.key == Problem::kVariants) draw_variants();
}

void ExportWindow::draw_section_tab(const AssetSection& section) {
    if (!section.form.empty()) draw_section(*services_.forms, container_, section, nullptr, export_->form, form_, true);
    else if (auto changed = draw_from_schema(section, export_->form)) export_->form.forms[section.id] = std::move(*changed);
}

// ---- Metadata

void ExportWindow::draw_field(const std::string& name, const std::string& hint, std::string asset::AssetState::* field) {
    if (auto text = text_field(name.c_str(), hint, export_->form.*field)) export_->form.*field = std::move(*text);
}

// The scripts of all sections run for it: only when something in them is another.
const std::string& ExportWindow::subtype() {
    const asset::AssetState& now = export_->form;
    if (!subtype_ || subtype_->type != now.type || subtype_->forms != now.forms) subtype_ = {now.type, now.forms, export_->subtype(*services_.forms)};
    return subtype_->is;
}

void ExportWindow::draw_metadata() {
    group_heading("Identity");
    draw_field(container_.noun + " ID", "e.g. " + asset::qualified(services_.targets.active(), container_.example_id), &asset::AssetState::id);
    if (!container_.id_list.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Taken IDs...##taken")) ids_.show_ids(container_);
    }
    draw_field(container_.noun + " Name", "e.g. " + container_.example_name, &asset::AssetState::name);

    group_heading("Classification");
    draw_types();
    // Where the folder follows from the type it stands below that, else below the section it follows from.
    const auto folder = [this] { dim("Exports into " + services_.shown_folder(container_, subtype())); };
    const bool placed = !container_.folder_by.empty(), typed = !container_.types.empty();
    if (placed && typed) folder();
    draw_field("Pack", "e.g. default, expansion_1", &asset::AssetState::pack);
    for (const AssetSection* const s : services_.forms->sections(container_.id, true)) {
        if (!s->metadata || (!s->form.empty() && !services_.forms->draws(*s))) continue;
        group_heading(s->title);
        draw_section_tab(*s);
    }
    if (placed && !typed) folder();

    group_heading("Attribution");
    draw_field("Author", "Creator name or studio", &asset::AssetState::author);
    ImGui::TextUnformatted("Description");
    if (auto text = text_area("##desc", export_->form.description)) export_->form.description = std::move(*text);
}

void ExportWindow::draw_types() {
    if (container_.types.empty()) return;
    std::string& now = export_->form.type;
    const auto known = std::ranges::find(container_.types, now, &AssetContainer::Type::id);
    if (!ImGui::BeginCombo((container_.noun + " Type").c_str(), known != container_.types.end() ? known->title.c_str() : now.c_str())) return;
    for (const AssetContainer::Type& t : container_.types) {
        const bool locked = !export_->model && t.needs_model;
        if (ImGui::Selectable(t.title.c_str(), t.id == now, locked ? ImGuiSelectableFlags_Disabled : 0)) now = t.id;
        if (locked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Needs a model - export it from the model viewer (Tools > Export %s...)", container_.name.c_str());
        }
    }
    ImGui::EndCombo();
}

// ---- States and variants

Services::Picked ExportWindow::into(std::vector<AssetExport::Row> AssetExport::* rows, std::size_t row, std::string AssetExport::Row::* field) {
    return [this, rows, row, field, opened = opened_](const asset::Part&, const fs::path& path) {
        if (!export_ || opened != opened_ || row >= ((*export_).*rows).size()) return;
        ((*export_).*rows)[row].*field = to_utf8(path);
    };
}

void ExportWindow::draw_states() {
    group_heading("States (Optional)");
    if (container_.states.own()) return draw_own_states();
    dim("Each state may override the model and/or bind an animation clip.");
    gap(4);
    if (export_->states.empty()) dim("No states declared.");
    draw_rows(export_->states, "e.g. idle", !container_.states.clip.empty(), "+ Add State##state_add");
}

void ExportWindow::draw_variants() {
    group_heading("Texture Variants (Optional)");
    dim("A variant without a model override resolves to the base OMO at runtime.");
    gap(4);
    if (export_->variants.empty()) dim("No variants declared.");
    draw_rows(export_->variants, "e.g. angus", false, "+ Add Variant##variant_add");
}

void ExportWindow::draw_rows(std::vector<AssetExport::Row>& rows, const char* name_hint, bool clips, const char* add) {
    const auto list = &rows == &export_->states ? &AssetExport::states : &AssetExport::variants;
    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        AssetExport::Row& row = rows[i];
        ImGui::PushID(static_cast<int>(i));
        if (auto name = text_field("##name", name_hint, row.name, kNameField)) row.name = std::move(*name);
        ImGui::SameLine();
        if (soft_danger_button("Remove", {points(kRemoveButton), 0})) gone = i;
        const SlotUse model = file_slot("Model:", name_of(row.file), "", "(use base OMO)", row.file);
        if (model == SlotUse::pick) services_.pick_model(into(list, i, &AssetExport::Row::file));
        if (model == SlotUse::clear) row.file.clear();
        if (clips) {
            const SlotUse clip = file_slot("Clip:", name_of(row.clip), "", "(no animation)", row.clip);
            if (clip == SlotUse::pick) services_.pick_clip(into(list, i, &AssetExport::Row::clip));
            if (clip == SlotUse::clear) row.clip.clear();
        }
        gap(4);
        ImGui::PopID();
    }
    if (gone) rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(*gone));
    gap(4);
    if (ImGui::Button(add, {points(120), 0})) rows.emplace_back();
}

// Java's SBOStatesSection: each state has a file of its own.
void ExportWindow::draw_own_states() {
    bool on = export_->with_states;
    if (ImGui::Checkbox("Enable named states", &on)) export_->enable_states(on);
    dim(export_->model ? "Each state uses its own .OMO model. The DEFAULT state is what places." : "Each state uses its own .OMT texture. The DEFAULT state is what places.");
    if (!export_->with_states) return;
    gap(6);
    auto& states = export_->states;
    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < states.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (draw_state_head(i)) gone = i;
        draw_own_state(i);
        gap(8);
        ImGui::PopID();
    }
    if (gone) {
        const int row = static_cast<int>(*gone);
        int& usual = export_->default_state;
        states.erase(states.begin() + row);
        if (usual >= static_cast<int>(states.size())) usual = std::max(0, static_cast<int>(states.size()) - 1);
        else if (usual > row) --usual;
    }
    if (ImGui::Button("+ Add state")) states.emplace_back();
}

bool ExportWindow::draw_state_head(std::size_t row) {
    const AssetExport::Row& state = export_->states[row];
    const bool usual = export_->default_state == static_cast<int>(row);
    const std::string path = asset::trimmed(state.file);
    const auto use = draw_head(row, {usual ? "DEFAULT" : "STATE", usual, asset::trimmed(state.name), path.empty() ? "no asset" : name_of(path),
                                {{"default", "Make default", !usual}, {"asset", "Replace asset..."}}});
    if (use.hovered == "default") {
        ImGui::SetTooltip("%s", usual ? "This is the default state" : ("The default state's asset is the " + lower(container_.noun) + "'s placed/base look").c_str());
    }
    if (use.hovered == "asset") ImGui::SetTooltip("Pick this state's %s", export_->model ? ".OMO model" : ".OMT texture");
    if (use.hovered == "remove") ImGui::SetTooltip("Remove this state");
    if (use.clicked == "default" && !usual) export_->default_state = static_cast<int>(row);
    if (use.clicked == "asset") {
        auto picked = into(&AssetExport::states, row, &AssetExport::Row::file);
        if (export_->model) services_.pick_model(std::move(picked));
        else services_.pick_texture(std::move(picked));
    }
    return use.clicked == "remove";
}

void ExportWindow::draw_own_state(std::size_t row) {
    AssetExport::Row& state = export_->states[row];
    gap(2);
    if (auto name = text_field("Name##state", "state name", state.name, kNameField)) state.name = std::move(*name);
    if (auto file = text_field("Source##state", export_->model ? "path/to/state.omo" : "path/to/state.omt", state.file)) state.file = std::move(*file);
    if (!export_->model || container_.states.clip.empty()) return;
    if (auto clip = text_field("Clip##state", "animation clip (.omanim, optional)", state.clip)) state.clip = std::move(*clip);
    ImGui::SameLine();
    if (ImGui::SmallButton("Browse...##clip")) services_.pick_clip(into(&AssetExport::states, row, &AssetExport::Row::clip));
    if (container_.states.choose_loop && !asset::trimmed(state.clip).empty()) {
        if (const auto loop = loop_list("Loop mode##state", state.loop)) state.loop = *loop;
    }
}

// ---- Writing it

void ExportWindow::write() {
    // A number that is taken is asked about before what is missing elsewhere is said; what was said before stands meanwhile.
    if (refused(export_->section_problem(*services_.forms))) return;
    const auto go_on = [this] {
        if (!export_ || refused(export_->problem(*services_.forms))) return;
        message_.clear();
        ask_where();
    };
    if (const auto taken = export_->conflict(*services_.forms, services_.objects)) ids_.ask(*taken, go_on);
    else go_on();
}

bool ExportWindow::refused(std::optional<asset::Problem> problem) {
    if (!problem) return false;
    message_ = std::move(problem->text);
    if (!problem->tab.empty()) selected_ = tab_of(tabs_, problem->tab);
    return true;
}

void ExportWindow::ask_where() {
    if (!export_) return;
    // Without a place among the game's files Java offers the same name every time.
    const bool placed = !container_.folder_by.empty();
    const std::string extension = services_.extension_of(container_);
    const std::string name = placed ? asset::file_name_for(services_.targets.active(), export_->form.name, container_) : container_.file_name + extension;
    fs::path folder = placed ? services_.game_folder(container_, export_->subtype(*services_.forms)) : fs::path();
    if (folder.empty()) folder = services_.around.folder();
    services_.dialog.save_file("Export " + container_.name, folder / from_utf8(name), extension, [this, opened = opened_](const fs::path& p) {
        if (export_ && opened == opened_) write_to(p);
    });
}

void ExportWindow::write_to(const fs::path& file) {
    std::string error;
    try {
        write_file(file, export_->bytes(*services_.forms), &error);
    } catch (const std::exception& e) {
        error = e.what();
    }
    if (!error.empty()) {
        log_error("{} export to {} failed: {}", container_.name, to_utf8(file), error);
        message_ = "Export failed. Check logs for details.";
        return services_.around.say(container_.name + " export failed");
    }
    services_.around.say("Exported " + container_.name + ": " + to_utf8(file.filename()));
    log_info("{} export successful: {}", container_.name, to_utf8(file));
    close();
    services_.objects.refresh();
    services_.around.on_file();
    if (on_written) on_written(file);
}

}  // namespace mason::editor::assetui
