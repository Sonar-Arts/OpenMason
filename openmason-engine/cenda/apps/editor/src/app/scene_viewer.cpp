#include "app/scene_viewer.hpp"

#include "app/cards.hpp"
#include "app/document_tabs.hpp"
#include "app/project_browser.hpp"
#include "app/ui.hpp"
#include "core/log.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <exception>
#include <utility>

namespace mason::editor {

// ---- An open scene ----------------------------------------------------------------------------------------------------------------------

OpenScene::OpenScene(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const OpenScene* before) : SceneDocument(project, std::move(shelf)) { look_as(before); }

OpenScene::OpenScene(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const fs::path& file, const OpenScene* before)
    : SceneDocument(project, std::move(shelf), file) {
    look_as(before);
    if (const auto& c = read_from().camera) set_camera(camera, *c);
    if (const auto& v = read_from().view) {
        grid = v->grid;
        axes = v->axes;
        unrendered = v->unrendered;
        snap = v->snap;
        if (v->snap_step > 0) snap_step = v->snap_step;
    }
}

void OpenScene::look_as(const OpenScene* before) {
    if (!before) return;
    camera = before->camera;
    grid = before->grid;
    axes = before->axes;
    unrendered = before->unrendered;
    snap = before->snap;
    snap_step = before->snap_step;
}

void OpenScene::put_view(omsc::Document& into) const {
    into.camera = camera_state(camera);
    omsc::View v;
    v.grid = grid;
    v.axes = axes;
    v.unrendered = unrendered;
    v.gizmo = !chosen.empty();
    v.snap = snap;
    v.snap_step = snap_step;
    into.view = v;
}

void OpenScene::forget_gone() {
    for (const std::string& id : std::vector(chosen.ids())) {
        if (const SceneInstance* const i = instance(id); !i || is_missing(*i)) chosen.remove(id);
    }
}

PlacedBox OpenScene::box_of(const SceneInstance& i) const {
    const ModelAsset& a = *model_of(i)->asset;
    return {{a.low, a.high}, transform_of(i.placed)};
}

// ---- Files ------------------------------------------------------------------------------------------------------------------------------

void SceneViewer::create() {
    auto made = std::make_shared<OpenScene>(session_, shelf_, active());
    drop_default();
    documents_.add(std::move(made));
}

void SceneViewer::create_default() {
    if (!documents_.all().empty()) return;
    create();
    default_ = documents_.all().back();
}

void SceneViewer::drop_default() {
    const auto untouched = std::static_pointer_cast<OpenScene>(default_.lock());
    default_.reset();
    if (untouched && untouched->path().empty() && !untouched->unsaved() && !untouched->history().can_undo() && !untouched->history().can_redo()) {
        documents_.close(untouched.get());
    }
}

bool SceneViewer::open_file(const fs::path& file, std::string* error) {
    if (const Document* open = documents_.find(file)) return documents_.activate(open), true;
    try {
        auto opened = std::make_shared<OpenScene>(session_, shelf_, file, active());
        for (const std::string& w : opened->warnings()) log_warning("{}: {}", to_utf8(file.filename()), w);
        drop_default();
        documents_.add(std::move(opened));
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

void SceneViewer::model_saved(const fs::path& omo) {
    for (const auto& d : documents_.all()) {
        std::string error;
        if (!static_cast<OpenScene&>(*d).reload(omo, &error) && !error.empty()) log_error("{} keeps the model it has: {}: {}", d->title(), to_utf8(omo.filename()), error);
    }
}

void SceneViewer::import_models() {
    OpenScene* const s = active();
    if (!s) return;
    if (!session_.is_open()) return told("Cannot import models: no project is open");
    const int count = s->import_models();
    told("Imported " + std::to_string(count) + " model(s) into the project");
}

// ---- Commands ---------------------------------------------------------------------------------------------------------------------------

void SceneViewer::place(const fs::path& omo, const Vec3& at) {
    OpenScene* const s = active();
    if (!s || dragging()) return;
    try {
        s->chosen.select(s->place(s->add_model(omo), "", at));
    } catch (const std::exception& e) {
        told(to_utf8(omo.filename()) + ": " + e.what());
        log_error("{} is not placed: {}", to_utf8(omo), e.what());
    }
}

void SceneViewer::duplicate_chosen() {
    OpenScene* const s = active();
    if (!s || dragging()) return;
    const auto made = s->duplicate(s->chosen_ids());
    if (made.empty()) return;
    s->chosen.clear();
    for (const std::string& id : made) s->chosen.toggle(id);
}

void SceneViewer::delete_chosen() {
    OpenScene* const s = active();
    if (!s || dragging()) return;
    for (const std::string& id : s->remove(s->chosen_ids())) s->chosen.remove(id);
}

void SceneViewer::choose_all() {
    OpenScene* const s = active();
    if (!s) return;
    s->chosen.clear();
    for (const SceneInstance* i : s->placed()) s->chosen.toggle(i->id);
}

void SceneViewer::choose_nothing() {
    if (OpenScene* const s = active()) s->chosen.clear();
}

void SceneViewer::look_at(OpenScene& s, std::span<const PlacedBox> all) {
    const Box b = around(all);
    if (!walking()) s.camera.set_target(b.middle());
    s.camera.set(std::max(b.extent(), 0.5f) * 3, s.camera.pitch(), s.camera.yaw(), s.camera.fov());
}

void SceneViewer::focus() {
    OpenScene* const s = active();
    if (!s) return;
    const auto ids = s->chosen_ids();
    if (ids.empty()) return frame_all();
    std::vector<PlacedBox> all;
    for (const std::string& id : ids) all.push_back(s->box_of(*s->instance(id)));
    look_at(*s, all);
}

void SceneViewer::frame_all() {
    OpenScene* const s = active();
    if (!s) return;
    std::vector<PlacedBox> all;
    for (const SceneInstance* i : s->placed()) {
        if (i->visible) all.push_back(s->box_of(*i));
    }
    look_at(*s, all);
}

void SceneViewer::toggle_grid() {
    if (OpenScene* const s = active()) s->grid = !s->grid;
}

void SceneViewer::edit_model() {
    const OpenScene* const s = active();
    const SceneInstance* const i = s ? s->first() : nullptr;
    const SceneModel* const m = i ? s->model_of(*i) : nullptr;
    if (!m) return;
    if (m->file.empty()) return told("'" + i->name + "' has no file to edit - import it into the project first");
    if (on_edit) on_edit(fs::path(m->file));
}

// ---- The windows ------------------------------------------------------------------------------------------------------------------------

void SceneViewer::draw_tabs() { draw_document_tabs(documents_, saving_); }

void SceneViewer::draw(float seconds) {
    create_default();
    const auto kept = documents_.all();  // whatever is pressed below
    OpenScene& s = *active();
    s.camera.mouse_sensitivity = static_cast<float>(preferences_.number(pref::kMouseSensitivity, 3));
    s.camera.pan_sensitivity = static_cast<float>(preferences_.number(pref::kPanSensitivity, 1));
    s.camera.update(seconds);
    s.forget_gone();
    std::erase_if(on_card_, [](const auto& m) { return m.second.of.expired(); });

    visible_ = focused_ = false;
    // No cross on this one: it is a tab in the middle.
    if (shown_.viewer) {
        if (ImGui::Begin(kView, nullptr, ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollWithMouse)) {
            visible_ = true;
            focused_ = ImGui::IsWindowFocused();
            ImGui::PushID(&s);
            draw_toolbar(s);
            ImGui::Separator();
            draw_view(s);
            ImGui::PopID();
        }
        ImGui::End();
    }
    if (shown_.outliner) {
        if (ImGui::Begin(kOutliner, &shown_.outliner)) {
            ImGui::PushID(&s);
            draw_outliner(s);
            ImGui::PopID();
        }
        ImGui::End();
    }
    if (shown_.inspector) {
        if (ImGui::Begin(kInspector, &shown_.inspector)) {
            ImGui::PushID(&s);
            draw_inspector(s);
            ImGui::PopID();
        }
        ImGui::End();
    }
    if (s.dragging() && !gizmo_.dragging() && !ImGui::IsAnyItemActive()) s.end("Transform Instance");  // its field is gone
}

// ---- The toolbar ------------------------------------------------------------------------------------------------------------------------

// The Java editor writes these two keys out.
std::string SceneViewer::tip(const std::string& text, const char* command) const {
    std::string key = key_of ? key_of(command) : "";
    if (key == "Del") key = "Delete";
    if (key == "Key 268") key = "Home";
    return key.empty() ? text : text + " (" + key + ")";
}

void SceneViewer::draw_toolbar(OpenScene& s) {
    const auto explain = [](const std::string& text) {
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
    };
    const auto divide = [] {
        ImGui::SameLine();
        ImGui::TextUnformatted("|");
        ImGui::SameLine();
    };
    const bool any = !s.chosen.empty();
    if (ImGui::Button("Add Model...") && on_add) on_add();
    ImGui::SameLine();
    ImGui::BeginDisabled(!any);
    if (ImGui::Button("Duplicate")) duplicate_chosen();
    explain(tip("Duplicate selected", "scene.duplicate"));
    ImGui::SameLine();
    if (ImGui::Button("Delete")) delete_chosen();
    explain(tip("Delete selected", "scene.delete"));
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(any ? "Focus" : "Frame All")) focus();
    explain(any ? tip("Frame the selection", "scene.focus") : tip("Frame the whole scene", "scene.frame_all"));

    divide();
    const auto history = [&](const char* label, bool can, const std::string& what, const char* command) {
        ImGui::BeginDisabled(!can);
        const bool pressed = ImGui::Button(label);
        ImGui::EndDisabled();
        if (can) explain(tip(std::string(label) + " " + what, command));
        if (pressed && !dragging()) label[0] == 'U' ? s.history().undo() : s.history().redo();
    };
    history("Undo", s.history().can_undo(), s.history().undo_label(), "edit.undo");
    ImGui::SameLine();
    history("Redo", s.history().can_redo(), s.history().redo_label(), "edit.redo");

    ImGui::SameLine();
    ImGui::TextUnformatted("|");
    struct Mode {
        const char *label, *command;
        Gizmo::Mode mode;
    };
    for (const Mode& m : {Mode{"Move", "scene.gizmo_move", Gizmo::Mode::move}, Mode{"Rotate", "scene.gizmo_rotate", Gizmo::Mode::turn},
                          Mode{"Scale", "scene.gizmo_scale", Gizmo::Mode::scale}}) {
        ImGui::SameLine();
        const bool on = gizmo_.mode == m.mode;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(m.label)) set_gizmo(m.mode);
        if (on) ImGui::PopStyleColor();
        explain(tip(m.label, m.command));
    }

    divide();
    ImGui::Checkbox("Grid", &s.grid);
    explain(tip("Toggle grid", "scene.toggle_grid"));
    ImGui::SameLine();
    ImGui::Checkbox("Unrendered", &s.unrendered);
    explain("Flat grey, untextured view");
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &s.snap);
    if (s.snap) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(points(70));
        ImGui::DragFloat("##snapIncrement", &s.snap_step, 0.01f, 0.01f, 10.0f, "%.2f");
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset View")) s.camera.reset();
}

// ---- The view ---------------------------------------------------------------------------------------------------------------------------

void SceneViewer::place_gizmo(OpenScene& s) {
    gizmo_.snap = {s.snap, s.snap_step, 0, 0};
    const SceneInstance* const first = s.first();
    if (!first) return;
    const Box b = box_of(s.box_of(*first));
    // As large as when it was taken hold of, until that ends.
    gizmo_.place(b.middle(), gizmo_.dragging() ? gizmo_.size() : Gizmo::size_for(b.low, b.high));
}

ViewportPanel::Hold SceneViewer::hold(OpenScene& s) {
    const auto now = [&s]() -> Transform { return s.first() ? transform_of(s.first()->placed) : Transform{}; };
    const auto set = [this, &s, now](const Transform& to) {
        if (!s.dragging()) {
            if (to == now()) return;
            s.begin();
            // The others follow the first one, and those that are locked stay.
            grabbed_.assign(1, {s.chosen.first(), now()});
            for (const std::string& id : s.chosen_ids()) {
                if (const SceneInstance& i = *s.instance(id); !i.locked && id != s.chosen.first()) grabbed_.emplace_back(id, transform_of(i.placed));
            }
            constexpr const char* labels[] = {"Move Instance", "Rotate Instance", "Scale Instance"};
            drag_label_ = std::string(labels[static_cast<int>(gizmo_.mode)]) + (grabbed_.size() > 1 ? "s" : "");
        }
        const Transform from = grabbed_.front().second;
        for (std::size_t i = 0; i < grabbed_.size(); ++i) s.move(grabbed_[i].first, i == 0 ? to : following(grabbed_[i].second, from, to));
    };
    return {gizmo_, now, set, [](const Transform&) {}};
}

void SceneViewer::render(OpenScene& s, int width, int height) {
    std::vector<Scene> scenes;
    for (const SceneInstance* i : s.placed()) {
        if (!i->visible) continue;
        const auto& asset = s.model_of(*i)->asset;
        OnCard& on = on_card_[asset.get()];
        if (!on.model) on = {asset, std::make_unique<GpuModel>(*asset)};
        Scene scene;
        scene.asset = asset.get();
        scene.model = on.model.get();
        scene.placed = matrix_of(transform_of(i->placed));
        scenes.push_back(scene);
    }
    // A box around each that is chosen, seen through everything, the first one's in a stronger colour.
    mdd_style line{{1.0f, 0.62f, 0.15f, 0.9f}, 1, 0, MDD_THROUGH, 0};
    std::vector<std::string> marked = s.chosen_ids();
    std::ranges::stable_partition(marked, [&](const std::string& id) { return id == s.chosen.first(); });
    for (const std::string& id : marked) {
        const SceneInstance& i = *s.instance(id);
        if (!i.visible) continue;
        const Box b = box_of(s.box_of(i));
        const double low[3] = {b.low[0], b.low[1], b.low[2]}, high[3] = {b.high[0], b.high[1], b.high[2]};
        mdd_box(panel_.viewport().shapes(), low, high, &line);
        line.color[1] = 0.85f, line.color[2] = 0.45f;
    }
    place_gizmo(s);
    if (s.first()) draw_gizmo(gizmo_, panel_.viewport().shapes());
    ViewOptions options;
    options.grid = s.grid;
    options.unrendered = s.unrendered;
    panel_.viewport().render(width, height, s.camera, scenes, options);
}

void SceneViewer::draw_view(OpenScene& s) {
    place_gizmo(s);
    const SceneInstance* const first = s.first();
    const ViewportPanel::Hold held = hold(s);
    view_ = panel_.draw(s.camera, [&](int width, int height) { render(s, width, height); }, first && !first->locked ? &held : nullptr);
    if (s.dragging() && !gizmo_.dragging() && !drag_label_.empty()) {
        s.end(std::exchange(drag_label_, {}));
        grabbed_.clear();
    }
    take_drop(s);
    if (view_.clicked) take_click(s);
}

void SceneViewer::take_click(OpenScene& s) {
    const ImGuiIO& io = ImGui::GetIO();
    const Eye eye{s.camera.view(), s.camera.projection(view_.size.x / view_.size.y), view_.size.x, view_.size.y};
    std::vector<PlacedBox> boxes;
    std::vector<std::string> ids;
    for (const SceneInstance* i : s.placed()) {
        if (!i->visible || i->locked) continue;
        boxes.push_back(s.box_of(*i));
        ids.push_back(i->id);
    }
    const BoxHit hit = hit_box(ray_at(eye, io.MousePos.x - view_.at.x, io.MousePos.y - view_.at.y), boxes);
    if (hit.which < 0) {
        if (!io.KeyCtrl && !io.KeyShift) s.chosen.clear();
        return;
    }
    const std::string& id = ids[static_cast<std::size_t>(hit.which)];
    if (io.KeyCtrl) s.chosen.toggle(id);
    else if (io.KeyShift) s.chosen.select_to(id, s.placed());
    else s.chosen.select(id);
}

void SceneViewer::take_drop(OpenScene& s) {
    if (view_.size.x < 1 || view_.size.y < 1 || !ImGui::BeginDragDropTarget()) return;
    if (const auto file = accept_asset([](std::string_view type) { return type == "omo"; })) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const Eye eye{s.camera.view(), s.camera.projection(view_.size.x / view_.size.y), view_.size.x, view_.size.y};
        const Vec3 at = drop_point(eye, mouse.x - view_.at.x, mouse.y - view_.at.y);
        place(file->path, s.snap ? snapped_on_ground(at, s.snap_step) : at);
    }
    ImGui::EndDragDropTarget();
}

ImVec2 SceneViewer::on_screen(const Vec3& p) const {
    const OpenScene* const s = active();
    if (!s || view_.size.x < 1 || view_.size.y < 1) return {};
    const auto on = on_picture({s->camera.view(), s->camera.projection(view_.size.x / view_.size.y), view_.size.x, view_.size.y}, p);
    return on ? ImVec2{view_.at.x + (*on)[0], view_.at.y + (*on)[1]} : ImVec2{};
}

// ---- The outliner -----------------------------------------------------------------------------------------------------------------------

bool SceneViewer::matches_filter(const std::string& name) const {
    std::string_view wanted = filter_;
    while (!wanted.empty() && wanted.front() == ' ') wanted.remove_prefix(1);
    while (!wanted.empty() && wanted.back() == ' ') wanted.remove_suffix(1);
    return lower(name).contains(lower(wanted));
}

void SceneViewer::draw_outliner(OpenScene& s) {
    if (const std::size_t count = s.wanting_import(); count > 0) {
        ImGui::TextWrapped("%s", (std::to_string(count) + " model(s) are not in this project.").c_str());
        if (ImGui::Button("Import to project")) import_models();
        ImGui::Separator();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##sceneFilter", "Filter instances...", &filter_);

    std::function<void()> then;  // once the list is drawn: it changes it
    const auto placed = s.placed();
    if (placed.empty()) ImGui::TextDisabled("Scene is empty.");
    for (const SceneInstance* const i : placed) {
        if (!matches_filter(i->name)) continue;
        ImGui::PushID(i->id.c_str());
        if (ImGui::SmallButton(i->visible ? "O" : "-")) then = [&s, id = i->id, to = !i->visible] { s.show(id, to); };
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i->visible ? "Visible" : "Hidden");
        ImGui::SameLine();
        if (ImGui::SmallButton(i->locked ? "L###lock" : " ###lock")) then = [&s, id = i->id, to = !i->locked] { s.lock(id, to); };
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i->locked ? "Locked" : "Unlocked");
        ImGui::SameLine();
        if (i->id == renaming_) draw_rename(s, *i, then);
        else draw_row(s, *i, then);
        ImGui::PopID();
    }

    if (const auto missing = s.missing(); !missing.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("Missing model (%zu):", missing.size());
        for (const SceneInstance* const i : missing) {
            if (!matches_filter(i->name)) continue;
            ImGui::PushID(i->id.c_str());
            ImGui::TextDisabled("  %s  (missing)", i->name.c_str());
            if (ImGui::IsItemHovered()) {
                const SceneModel* const m = s.model_of(*i);
                ImGui::SetTooltip("Model '%s' could not be loaded.\nThis placement is kept in the file and comes back once the model is available.",
                                  (m ? m->source_name : i->model).c_str());
            }
            ImGui::PopID();
        }
    }
    if (then && !dragging()) then();
}

void SceneViewer::draw_row(OpenScene& s, const SceneInstance& i, std::function<void()>& then) {
    const SceneModel::From from = s.model_of(i)->from;
    const std::string label = i.name + (from == SceneModel::From::changed_file ? "  *" : from == SceneModel::From::copy ? "  (embedded)" : "") + "###row";
    if (ImGui::Selectable(label.c_str(), s.chosen.has(i.id), ImGuiSelectableFlags_AllowDoubleClick)) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl) s.chosen.toggle(i.id);
        else if (io.KeyShift) s.chosen.select_to(i.id, s.placed());
        else s.chosen.select(i.id);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) focus();
    }
    if (!ImGui::BeginPopupContextItem("##menu")) return;
    const auto with_it = [&](void (SceneViewer::*what)()) {
        then = [this, &s, id = i.id, what] {
            s.chosen.select(id);
            (this->*what)();
        };
    };
    if (ImGui::MenuItem("Focus")) with_it(&SceneViewer::focus);
    if (ImGui::MenuItem("Rename")) renaming_ = i.id, new_name_ = i.name, rename_starts_ = true;
    if (ImGui::MenuItem("Duplicate")) with_it(&SceneViewer::duplicate_chosen);
    if (ImGui::MenuItem("Edit Model...")) with_it(&SceneViewer::edit_model);
    ImGui::Separator();
    if (ImGui::MenuItem("Delete")) with_it(&SceneViewer::delete_chosen);
    ImGui::EndPopup();
}

void SceneViewer::draw_rename(OpenScene& s, const SceneInstance& i, std::function<void()>& then) {
    if (std::exchange(rename_starts_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    const bool entered = ImGui::InputText("##rename", &new_name_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (entered || ImGui::IsItemDeactivatedAfterEdit()) {
        then = [&s, id = i.id, name = new_name_] { s.rename(id, name); };
        renaming_.clear();
    } else if (ImGui::IsItemDeactivated()) {
        renaming_.clear();
    }
}

// ---- The inspector ----------------------------------------------------------------------------------------------------------------------

void SceneViewer::draw_inspector(OpenScene& s) {
    if (const SceneInstance* const i = s.first()) return draw_instance(s, *i);
    inspected_.clear();
    ImGui::TextDisabled("No instance selected.");
    ImGui::Separator();
    ImGui::TextUnformatted(s.name().c_str());
    ImGui::TextDisabled("%zu instance(s), %zu model(s)", s.placed().size(), s.models().size());
    if (const auto missing = s.missing(); !missing.empty()) ImGui::TextDisabled("%zu placement(s) with a missing model", missing.size());
}

void SceneViewer::draw_instance(OpenScene& s, const SceneInstance& i) {
    // Not while somebody types or drags, and what moves in the view does not count: there an item is active, too.
    const bool other = std::exchange(inspected_, i.id) != i.id;
    if (other || !ImGui::IsAnyItemActive()) {
        name_ = i.name;
        position_ = i.placed.position;
        rotation_ = i.placed.rotation;
        scale_ = i.placed.scale;
    }
    if (s.chosen.size() > 1) ImGui::TextDisabled("%zu selected - editing the primary", s.chosen.size());

    const std::string id = i.id;
    if (ImGui::InputText("Name", &name_, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
        s.rename(id, name_);
        name_ = s.instance(id)->name;
    }
    const bool locked = s.instance(id)->locked;
    if (locked) ImGui::TextDisabled("Locked - unlock in the outliner to edit");
    ImGui::BeginDisabled(locked);
    // As long as it is dragged or typed into it is one step.
    const auto field = [&](const char* label, std::array<float, 3>& v, std::array<float, 3> Transform::*part, float speed, const char* verb) {
        const bool changed = ImGui::DragFloat3(label, v.data(), speed);
        if (ImGui::IsItemActivated()) s.begin();
        if (changed) {
            Transform t = transform_of(s.instance(id)->placed);
            t.*part = v;
            s.begin();
            s.move(id, t);
        }
        if (ImGui::IsItemDeactivated()) s.end(verb + s.instance(id)->name);
    };
    field("Position", position_, &Transform::position, 0.05f, "Move ");
    field("Rotation", rotation_, &Transform::rotation, 0.5f, "Rotate ");
    field("Scale", scale_, &Transform::scale, 0.01f, "Scale ");
    ImGui::EndDisabled();

    ImGui::Separator();
    const SceneModel& m = *s.model_of(*s.instance(id));
    ImGui::TextUnformatted("Model");
    ImGui::TextWrapped("%s", m.source_name.c_str());
    ImGui::TextDisabled("%s", name_of(m.from));
    if (ImGui::Button("Edit Model...")) edit_model();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open this model in the Model Editor.\nSaving there updates every instance that places it.");
}

}  // namespace mason::editor
