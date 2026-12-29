#include "app/uidoc/graph_window.hpp"

#include "app/cards.hpp"
#include "app/panel_rows.hpp"
#include "lua_signatures.hpp"
#include "uidoc/document_commands.hpp"
#include "view/gl.hpp"  // the key codes
#include "vocabulary.hpp"

#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {
constexpr const char *kTitle = "UI Behavior Graph", *kNewGraph = "New graph", *kConvert = "Convert to script";

// Those of the canvas: here they mean the copy, not the document behind it.
bool is_own_key(const KeyChord& k) {
    constexpr int kWithControl[] = {GLFW_KEY_Z, GLFW_KEY_Y, GLFW_KEY_C, GLFW_KEY_V, GLFW_KEY_D, GLFW_KEY_A};
    constexpr int kAlone[] = {GLFW_KEY_F, GLFW_KEY_F9};
    if (k.key == GLFW_KEY_DELETE || k.key == GLFW_KEY_BACKSPACE) return true;
    return k.ctrl ? std::ranges::find(kWithControl, k.key) != std::end(kWithControl) : std::ranges::find(kAlone, k.key) != std::end(kAlone);
}

}  // namespace

// --- The document -----------------------------------------------------------------------------------------

bool GraphWindow::is_open(const UiDocumentPtr& d) const {
    const std::vector<UiDocumentPtr> all = s_.documents.all();
    return d && std::ranges::find(all, d) != all.end();
}

// The screen that runs may be made anew at any time: it is asked for whenever something is looked up.
author::DocumentSource GraphWindow::source() {
    const auto assets = [this, doc = doc_]() -> AssetsInUse* {
        const UiDocumentPtr d = doc.lock();
        Screen* const screen = d ? s_.stage(*d).screen() : nullptr;
        return screen != nullptr ? &screen->assets() : nullptr;
    };
    return {[assets](const std::string& id) { return assets() != nullptr ? assets()->component(id) : nullptr; },
            [assets](const std::string& id) { return assets() != nullptr ? assets()->script(id) : std::nullopt; }};
}

void GraphWindow::open() {
    const UiDocumentPtr d = s_.documents.active();
    if (!d) return;
    if (doc_.lock() != d) close();
    if (!st_) {
        doc_ = d;
        base_ = d->shared_archive();
        revision_ = d->revision();
        st_.emplace(std::make_unique<GraphSession>(base_, base_->graphs.empty() ? "behaviors" : base_->graphs.begin()->first, source()));
        st_->jump = [this](const std::string& element) {
            if (jump) jump(element);
        };
    }
    visible_ = true;
    ImGui::SetWindowFocus(kId);
}

void GraphWindow::close() {
    visible_ = focused_ = false;
    st_.reset();
    shown_.clear();
    doc_.reset();
    base_.reset();
}

void GraphWindow::follow() {
    const UiDocumentPtr d = doc_.lock();
    if (!is_open(d)) return close();
    if (d->revision() == revision_) return;
    revision_ = d->revision();
    if (unsaved()) {
        st_->status = "Preview reloaded; the graph has unsaved edits and was not replaced";
        return;
    }
    base_ = d->shared_archive();
    if (author::value_of(*base_) == author::value_of(*st_->session->edited())) return;
    st_->session = std::make_unique<GraphSession>(base_, st_->graph(), source());
    st_->rebound(true);
    shown_ = st_->graph();
}

std::string GraphWindow::save() {
    const UiDocumentPtr d = doc_.lock();
    std::string problem = "The document was closed";
    if (is_open(d)) {
        s_.flush_pending(*d);  // Lua that is typed right now is part of what is merged
        const ArchivePtr edited = st_->session->edited();
        const bool done = d->execute(replace_graphs(*edited, base_));
        d->end_interaction();
        revision_ = d->revision();
        problem = done ? "" : d->message;
        if (done) {
            base_ = edited;
            st_->session->mark_saved();
        }
    }
    return st_->status = problem;
}

std::string GraphWindow::apply() { return unsaved() && is_open(doc_.lock()) ? save() : ""; }

// --- The window -------------------------------------------------------------------------------------------

void GraphWindow::draw() {
    focused_ = false;
    if (!st_) return;
    follow();
    if (!st_ || !visible_) return;
    Screen* const screen = s_.stage(*doc_.lock()).screen();
    st_->running = screen != nullptr && screen->has_debugger() ? screen : nullptr;
    st_->debug = st_->running != nullptr ? screen->graph_debug() : Screen::GraphDebug();
    st_->time = st_->running != nullptr ? screen->script_state().time : 0;
    if (shown_ != st_->graph()) {
        if (!shown_.empty()) show_graph();
        shown_ = st_->graph();
    }
    ImGui::SetNextWindowSize({points(1180), points(720)}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin((std::string(kTitle) + (unsaved() ? " *" : "") + kId).c_str(), &visible_, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        s_.keys_claimed |= focused_ && is_own_key(pressed_key());
        toolbar();
        ImGui::Separator();
        main_area();
        dialogs();
    }
    ImGui::End();
}

void GraphWindow::show_graph() {
    shown_ = st_->graph();
    st_->show_body("");
    st_->chosen.clear();
    st_->rebound(false);
    st_->frame_all = true;
}

void GraphWindow::toolbar() {
    GraphState& st = *st_;
    ImGui::SetNextItemWidth(points(150));
    if (ImGui::BeginCombo("Graph", st.graph().c_str())) {
        const ArchivePtr hold = st.session->document();
        for (const auto& [id, graph] : hold->graphs) {
            if (!ImGui::Selectable(id.c_str(), id == st.graph()) || id == st.graph()) continue;
            st.session->switch_graph(id);
            show_graph();
            st.status.clear();
        }
        ImGui::Separator();
        if (ImGui::Selectable("New graph...")) dialog_ = kNewGraph;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(150));
    if (ImGui::BeginCombo("Body", st.body.empty() ? "Event Graph" : ("fn " + st.body).c_str())) {
        if (ImGui::Selectable("Event Graph", st.body.empty())) st.show_body("");
        for (const author::GraphFunction& f : st.session->graph().functions) {
            if (ImGui::Selectable(("fn " + f.id).c_str(), f.id == st.body)) st.show_body(f.id);
        }
        ImGui::EndCombo();
    }
    const auto step = [&](const char* label, bool can, const std::string& what, const char* key, auto&& go) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!can);
        const bool pressed = ImGui::Button(label);
        ImGui::EndDisabled();
        help_even_if_disabled((can ? std::string(label) + " " + what + "  (" + key + ")" : std::string("Nothing to ") + (label[0] == 'U' ? "undo" : "redo")).c_str());
        if (pressed) go();
    };
    step("Undo", st.session->can_undo(), st.session->undo_label(), "Ctrl+Z", [&] { st.undo(); });
    step("Redo", st.session->can_redo(), st.session->redo_label(), "Ctrl+Y", [&] { st.redo(); });
    ImGui::SameLine();
    if (ImGui::Button(unsaved() ? "Save *" : "Save")) {
        if (doc_.lock()->path().empty() && save_document) save_document();
        else save();
    }
    help_even_if_disabled("Write the document and hot-reload the preview");
    ImGui::SameLine();
    ImGui::Checkbox("Show Lua", &show_lua_);
    ImGui::SameLine();
    if (ImGui::Button("Convert to script...")) dialog_ = kConvert;
    ImGui::SameLine();
    if (ImGui::Button("Frame all")) canvas_.frame_all(st);
    ImGui::SameLine();
    if (ImGui::Button("Arrange")) {
        st.session->edit([&](Graphs& e) { e.arrange(st.body); });
        st.frame_all = true;
    }
    help_even_if_disabled("Lay this body out by event and exec depth (undoable)");
}

void GraphWindow::main_area() {
    constexpr ImGuiWindowFlags kStill = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float height = room.y - ImGui::GetTextLineHeightWithSpacing() - 4;
    side_width_ = std::clamp(side_width_, points(240), std::max(points(240), room.x - points(260)));
    if (ImGui::BeginChild("##graphMain", {room.x - side_width_ - 8, height}, 0, kStill)) {
        const float canvas = show_lua_ ? std::max(points(120), ImGui::GetContentRegionAvail().y * 0.62f) : 0;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        const bool shown = ImGui::BeginChild("##graphCanvasArea", {0, canvas}, 0, kStill);
        ImGui::PopStyleVar();
        if (shown) canvas_.draw(*st_, focused_);
        ImGui::EndChild();
        if (show_lua_) lua_.draw(*st_);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::InvisibleButton("##graphSplitter", {6, std::max(1.f, height)});
    if (ImGui::IsItemActive()) side_width_ -= ImGui::GetIO().MouseDelta.x;
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    ImGui::SameLine();
    if (ImGui::BeginChild("##graphSide", {side_width_, height}, ImGuiChildFlags_Borders)) side();
    ImGui::EndChild();
    status();
}

void GraphWindow::side() {
    const std::size_t problems = st_->session->diagnostics().size();
    if (!ImGui::BeginTabBar("##graphSideTabs")) return;
    const auto tab = [](const char* label, auto&& draw) {
        if (!ImGui::BeginTabItem(label)) return;
        draw();
        ImGui::EndTabItem();
    };
    tab("Inspector", [&] { inspector_.draw(*st_); });
    tab("Data", [&] { data_.draw(*st_); });
    tab(("Problems (" + std::to_string(problems) + ")###problems").c_str(), [&] { draw_graph_problems(*st_); });
    tab("Debug", [&] { draw_graph_debug(*st_); });
    ImGui::EndTabBar();
}

void GraphWindow::status() {
    if (!st_->status.empty()) return status_line(Tone::warning, st_->status);
    const long percent = std::lround(st_->view().zoom() / static_cast<double>(points(1)) * 100);
    ImGui::TextDisabled("%d selected | zoom %ld%% | Right-click: add node | Space/middle-drag: pan | Alt+click pin: unlink | F9: breakpoint", static_cast<int>(st_->chosen.size()), percent);
}

// --- Dialogs ----------------------------------------------------------------------------------------------

void GraphWindow::dialogs() {
    if (dialog_ != nullptr) {
        if (dialog_ == kConvert) convert_errors_.clear(), message_.clear();
        ImGui::OpenPopup(std::exchange(dialog_, nullptr));
    }
    const auto dialog = [](const char* title, auto&& draw) {
        if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        draw();
        ImGui::EndPopup();
    };
    dialog(kNewGraph, [&] { new_graph_dialog(); });
    dialog(kConvert, [&] { convert_dialog(); });
}

void GraphWindow::new_graph_dialog() {
    ImGui::TextUnformatted("Graph id (lowercase part id, e.g. behaviors or menu/intro):");
    ImGui::SetNextItemWidth(points(320));
    ImGui::InputText("##newGraph", &new_graph_);
    if (!message_.empty()) toned_text(Tone::error, message_);
    if (ImGui::Button("Create")) {
        const std::string id(author::stripped(new_graph_));
        if (!author::is_part_id(id)) {
            message_ = "'" + id + "' is not a part id (lowercase letters, digits, _ - and / only)";
        } else if (st_->session->document()->graphs.contains(id)) {
            message_ = "A graph named " + id + " exists";
        } else {
            st_->session->switch_graph(id);
            show_graph();
            st_->status.clear();
            new_graph_.clear();
            message_.clear();
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        message_.clear();
        ImGui::CloseCurrentPopup();
    }
}

void GraphWindow::convert_dialog() {
    ImGui::TextWrapped("Copies the generated Lua into a new editable module scripts/<id>.lua. The graph stays; the copy is yours from now on.");
    ImGui::SetNextItemWidth(points(320));
    ImGui::InputText("Module id", &module_);
    if (!message_.empty()) toned_text(Tone::error, message_);
    for (const std::string& e : convert_errors_) toned_text(Tone::error, e);
    if (ImGui::Button("Convert")) {
        const std::string id(author::stripped(module_));
        convert_errors_.clear();
        try {
            for (const author::GraphDiagnostic& d : st_->session->convert_to_script(id)) convert_errors_.push_back(to_text(d, st_->graph()));
            message_ = convert_errors_.empty() ? "" : "The graph does not compile; nothing was converted:";
        } catch (const std::invalid_argument& e) {
            message_ = e.what();
        }
        if (message_.empty()) {
            st_->status = "Converted to scripts/" + id + ".lua (save to keep it)";
            module_.clear();
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
}

}  // namespace mason::editor::uiwork
