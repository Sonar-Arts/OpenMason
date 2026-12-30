// The states of an asset. Where each has what it is about for itself this is Java's SBOStatesEditor, where they only replace the model
// its SBEStatesEditor.
#include "app/asset/editor_window.hpp"
#include "app/asset/tab_widgets.hpp"
#include "asset/container.hpp"

#include <algorithm>

namespace mason::editor::assetui {

namespace {

std::string size_of(const asset::Part& p, const char* none) { return p ? asset::human_bytes(p.bytes->size()) : none; }
std::string label_of(const asset::Part& p, const char* none) { return !p ? none : p.label.empty() ? "(loaded)" : p.label; }

}  // namespace

void EditorWindow::draw_states() {
    const auto states = state().states;  // as they are at the beginning of the frame
    const bool own = container_.states.own();
    if (states.empty()) {
        dim(own ? "No states declared. This " + container_.name + " has a single embedded " + (state().model ? ".OMO model." : ".OMT texture.")
                : "No states declared. Add one to attach a per-state model override or animation clip.");
    } else {
        line("Declared states (" + std::to_string(states.size()) + ")");
        dim(!own            ? "Per-state model overrides fall back to the base OMO when unset."
            : state().model ? "Each state carries its own .OMO model. The DEFAULT state is what places."
                            : "Each state carries its own .OMT texture. The DEFAULT state is what places.");
    }
    gap(6);
    ImGui::Separator();
    gap(4);

    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < states.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (draw_state_head(i, states[i])) gone = i;
        gap(2);
        dim("  ");
        ImGui::SameLine();
        if (const auto name = text_field("Name##state", "state name", states[i].name, kNameField)) {
            edit("Rename State", "state.name." + std::to_string(i), [&](asset::AssetState& s) { s.states[i].name = *name; });
        }
        if (!own) draw_state_files(i, states[i]);
        else if (state().model && !container_.states.clip.empty()) draw_state_clip(i, states[i]);
        if (const std::string problem = asset::state_problem(container_, state(), i); !problem.empty()) error_line(problem);
        gap(8);
        ImGui::PopID();
    }
    if (gone) {
        edit("Remove State", "", [&](asset::AssetState& s) {
            const int row = static_cast<int>(*gone);
            s.states.erase(s.states.begin() + row);
            const int left = static_cast<int>(s.states.size());
            if (s.default_state >= left) s.default_state = std::max(0, left - 1);
            else if (s.default_state > row) --s.default_state;
        });
    }
    if (ImGui::Button("+ Add state")) {
        const std::size_t row = state().states.size();
        edit("Add State", "", [&](asset::AssetState& s) {
            s.states.emplace_back().name = "state" + std::to_string(row + 1);
            if (row == 0) s.default_state = 0;
        });
        if (own) pick_content(row);
    }
}

bool EditorWindow::draw_state_head(std::size_t row, const asset::State& s) {
    const std::string name = asset::trimmed(s.name);
    if (!container_.states.own()) {
        const auto use = draw_head(row, {"STATE", false, name, "model: " + label_of(s.content, "base OMO") + "   clip: " + label_of(s.clip, "none"), {}});
        if (use.hovered == "remove") ImGui::SetTooltip("Remove this state");
        return use.clicked == "remove";
    }
    const bool usual = state().default_state == static_cast<int>(row);
    const auto use = draw_head(row, {usual ? "DEFAULT" : "STATE", usual, name, (s.content.label.empty() ? "(unset)" : s.content.label) + "  " + size_of(s.content, "no bytes"),
                                {{"default", "Make default", !usual}, {"asset", "Replace asset..."}}});
    if (use.hovered == "default") {
        const std::string what = lower(container_.types.empty() ? container_.noun : container_.types.front().title);
        ImGui::SetTooltip("%s", usual ? "This is the default state" : ("The default state's asset is the " + what + "'s placed/base look").c_str());
    }
    if (use.hovered == "asset") ImGui::SetTooltip("Swap this state's embedded %s", state().model ? ".OMO model" : ".OMT texture");
    if (use.hovered == "remove") ImGui::SetTooltip("Remove this state");
    if (use.clicked == "default" && !usual) edit("Make State Default", "", [&](asset::AssetState& a) { a.default_state = static_cast<int>(row); });
    if (use.clicked == "asset") pick_content(row);
    return use.clicked == "remove";
}

// ---- With content of its own: a clip, and how it repeats

void EditorWindow::draw_state_clip(std::size_t row, const asset::State& s) {
    dim("  ");
    ImGui::SameLine();
    if (s.clip) {
        line("Clip: " + (s.clip.label.empty() ? "?" : s.clip.label) + "  (" + size_of(s.clip, "") + ")");
        ImGui::SameLine();
        if (container_.states.choose_loop) {
            if (const auto loop = loop_list("##clip_loop", s.loop)) edit("Set Loop Mode", "", [&](asset::AssetState& a) { a.states[row].loop = *loop; });
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("Replace clip...")) pick_state_clip(row);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear clip")) {
            edit("Clear Clip", "", [&](asset::AssetState& a) {
                a.states[row].clip = {};
                a.states[row].loop = asset::Loop::clip;
            });
        }
    } else {
        dim("Clip: none");
        ImGui::SameLine();
        if (ImGui::SmallButton("Set clip...")) pick_state_clip(row);
    }
    ImGui::PushID("animBridge");
    dim("  ");
    ImGui::SameLine();
    draw_clip_links(row, s);
    ImGui::PopID();
}

// ---- With a model instead of the asset's, or none

void EditorWindow::draw_state_files(std::size_t row, const asset::State& s) {
    const SlotUse model = file_slot("Model:", s.content);
    if (model == SlotUse::pick) pick_content(row);
    if (model == SlotUse::clear) edit("Clear Model", "", [&](asset::AssetState& a) { a.states[row].content = {}; });
    if (container_.states.clip.empty()) return;
    const SlotUse clip = file_slot("Clip:", s.clip);
    if (clip == SlotUse::pick) pick_state_clip(row);
    if (clip == SlotUse::clear) edit("Clear Clip", "", [&](asset::AssetState& a) { a.states[row].clip = {}; });

    ImGui::PushID("animBridge");
    ImGui::Indent(points(20));
    dim("");
    ImGui::SameLine(points(80));
    draw_clip_links(row, s);
    ImGui::Unindent(points(20));
    ImGui::PopID();
}

// ---- The clip and the Animation workspace

void EditorWindow::draw_clip_links(std::size_t row, const asset::State& s) {
    if (ImGui::SmallButton("From editor")) {
        if (auto clip = services_.around.clip()) set_clip(row, {asset::blob(std::move(clip->bytes)), "(editor: " + clip->name + ")"});
    }
    tip("Embed the clip currently open in the Animation Editor as this state's clip.");
    if (!s.clip) return;
    ImGui::SameLine();
    if (ImGui::SmallButton("Edit in editor")) open_clip(s);
    tip("Open this state's embedded clip in the Animation Editor. Use 'From editor' afterwards to write the edited clip back.");
}

void EditorWindow::open_clip(const asset::State& s) {
    const std::string name = container_.name + " state '" + asset::trimmed(s.name) + "' " + (s.clip.label.empty() ? "(embedded)" : s.clip.label);
    const asset::Blob& model = s.content && state().model ? s.content.bytes : state().main(container_);
    std::string error;
    try {
        if (services_.around.open_clip(*s.clip.bytes, name, model && state().model ? services_.as_file(model) : fs::path(), &error)) return;
    } catch (const std::exception& e) {
        error = e.what();
    }
    services_.around.say(name + ": " + error);
}

void EditorWindow::set_clip(std::size_t row, asset::Part clip) {
    edit("Set Clip", "", [&](asset::AssetState& a) {
        if (row >= a.states.size()) return;
        asset::State& s = a.states[row];
        s.clip_loops = asset::clip_info(*clip.bytes).loop;
        s.clip = std::move(clip);
        s.loop = asset::Loop::clip;
    });
}

void EditorWindow::pick_state_clip(std::size_t row) {
    services_.pick_clip([this, row, d = std::weak_ptr(document_)](asset::Part file, const fs::path&) {
        if (d.lock() == document_ && document_) set_clip(row, std::move(file));
    });
}

void EditorWindow::pick_content(std::size_t row) {
    const auto set = [apply = later(), row](asset::Part file, const fs::path&) {
        apply("Replace Asset", [&](asset::AssetState& s) {
            if (row < s.states.size()) s.states[row].content = std::move(file);
        });
    };
    if (state().model) services_.pick_model(set);
    else services_.pick_texture(set);
}

}  // namespace mason::editor::assetui
