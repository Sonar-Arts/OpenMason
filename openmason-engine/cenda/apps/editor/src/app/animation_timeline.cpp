// The timeline of the Animation workspace: the transport, and the keys of the chosen layer row by row.
#include "app/animation_workspace.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace mason::editor {

namespace {

// As the Java editor's: on the last item, at once.
void tip(const char* text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

constexpr ImU32 kKey = 0xFFE0E0E0, kOtherKey = 0xFFB0B0B0, kChosenKey = 0xFF40C8FF, kPlayhead = 0xFF4060FF;

}  // namespace

void AnimationWorkspace::draw_timeline(OpenAnimation& a) {
    draw_transport(a, *a.state());
    draw_rows(a, *a.state());
}

void AnimationWorkspace::draw_transport(OpenAnimation& a, const AnimationState& s) {
    const auto stand_at = [&](float time) {
        a.player.playing = false;
        a.player.seek(time);
    };
    if (ImGui::Button("|<")) stand_at(0);
    ImGui::SameLine();
    if (ImGui::Button(a.player.playing ? "Pause###play" : "Play###play")) toggle_play();
    tip("Space");
    ImGui::SameLine();
    if (ImGui::Button("<")) a.player.step(-1);
    ImGui::SameLine();
    if (ImGui::Button(">")) a.player.step(1);
    ImGui::SameLine();
    if (ImGui::Button(">|")) stand_at(s.duration);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(110));
    float time = a.player.time();
    if (ImGui::DragFloat("##animTime", &time, 0.005f, 0.f, s.duration, "t %.3f s")) stand_at(time);
    ImGui::SameLine();
    ImGui::TextDisabled("frame %ld / %ld", std::lround(a.player.time() * s.fps), std::lround(s.duration * s.fps));
    ImGui::SameLine();
    if (ImGui::Button("Key (K)")) key_joint();
    tip("Key the selected joint on the selected layer at the playhead");
    ImGui::SameLine();
    ImGui::Checkbox("FK only", &a.player.joints_only);
    tip("Show the layers without the control rig (the baked result includes it)");
    if (!s.root_joint.empty()) {
        ImGui::SameLine();
        ImGui::Checkbox("In place", &a.player.in_place);
        tip("Root motion preview: in place (travel removed) or extracted (the character moves)");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("| layer %s", a.layer_name(s).c_str());
}

void AnimationWorkspace::draw_rows(OpenAnimation& a, const AnimationState& s) {
    const float names = points(170), row_height = points(18), ruler = points(18);
    const ImVec2 room = ImGui::GetContentRegionAvail();
    if (!ImGui::BeginChild("##dopeSheet", {room.x, std::max(row_height * 3, room.y)}, ImGuiChildFlags_Borders)) {
        ImGui::EndChild();
        return;
    }
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float left = at.x + names, width = std::max(points(40), ImGui::GetContentRegionAvail().x - names - points(8)), duration = std::max(1e-3f, s.duration);
    rows_ = {{left, at.y + ruler + points(2)}, width, row_height, duration};
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const auto time_at = [&](float x) { return (x - left) / width * duration; };

    draw->AddRectFilled({left, at.y}, {left + width, at.y + ruler}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    const long frames = std::lround(duration * s.fps), step = std::max(1L, static_cast<long>(std::ceil(static_cast<float>(frames) / (width / points(40)))));
    for (long f = 0; f <= frames; f += step) {
        const float x = left + static_cast<float>(f) / static_cast<float>(std::max(1L, frames)) * width;
        draw->AddLine({x, at.y + ruler - points(6)}, {x, at.y + ruler}, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        draw->AddText({x + points(2), at.y + points(1)}, ImGui::GetColorU32(ImGuiCol_TextDisabled), std::to_string(f).c_str());
    }
    ImGui::SetCursorScreenPos({left, at.y});
    ImGui::InvisibleButton("##ruler", {width, ruler});
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        a.player.playing = false;
        a.player.seek_frame(time_at(mouse.x));
    }

    const auto rows = key_rows(s, a.layer);
    float y = rows_.at.y;
    bool menu = false;
    for (std::size_t i = 0; i < rows.size(); ++i, y += row_height) {
        draw_row(a, rows[i], y);
        const bool over = mouse.y >= y && mouse.y < y + row_height && mouse.x >= at.x && mouse.x < left + width;
        menu |= over && (rows[i].kind == KeyRow::Kind::joint || rows[i].kind == KeyRow::Kind::shape);
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetCursorScreenPos({at.x, y});
        ImGui::InvisibleButton("##row", {names + width, row_height});
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press_row(a, rows[i], mouse.x);
        ImGui::PopID();
    }
    const float playhead = left + a.player.time() / duration * width;
    draw->AddLine({playhead, at.y}, {playhead, y}, kPlayhead, 2);

    if (a.drag.keys) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const float moved = std::round((time_at(mouse.x) - a.drag.from) * s.fps) / s.fps;
            if (moved != a.drag.moved) {
                move_chosen(a, moved - a.drag.moved);
                a.drag.moved = moved;
            }
        } else {
            a.drag.keys = false;
            a.seal();
        }
    } else if (a.drag.playhead) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            a.player.playing = false;
            a.player.seek_frame(time_at(mouse.x));
        } else {
            a.drag.playhead = false;
        }
    }
    if (menu && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##keyMenu");
    draw_key_menu(a);
    ImGui::SetCursorScreenPos({at.x, y + points(4)});
    ImGui::Dummy({1, 1});
    ImGui::EndChild();
}

void AnimationWorkspace::draw_row(const OpenAnimation& a, const KeyRow& row, float y) const {
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    const float x0 = rows_.at.x - points(170), end = rows_.at.x + rows_.width, below = y + rows_.height, middle = y + rows_.height / 2, half = points(5);
    const bool plain = row.kind == KeyRow::Kind::joint || row.kind == KeyRow::Kind::shape;
    const bool joint = row.kind == KeyRow::Kind::joint && a.joint >= 0 && row.target == a.model().joints()[static_cast<std::size_t>(a.joint)].id;
    if (a.keys.is(row) || joint) draw->AddRectFilled({x0, y}, {end, below}, ImGui::GetColorU32(ImGuiCol_Header));
    draw->AddText({x0 + points(plain ? 10 : 2), y + points(2)}, ImGui::GetColorU32(plain ? ImGuiCol_Text : ImGuiCol_TextDisabled), row.label.c_str());
    draw->AddLine({rows_.at.x, below}, {end, below}, ImGui::GetColorU32(ImGuiCol_Separator));
    for (const float time : row.times) {
        const float x = rows_.at.x + time / rows_.duration * rows_.width;
        const bool chosen = a.keys.is(row) && a.keys.times.contains(time);
        draw->AddQuadFilled({x, middle - half}, {x + half, middle}, {x, middle + half}, {x - half, middle}, chosen ? kChosenKey : plain ? kKey : kOtherKey);
    }
}

// Its name chooses it, a key that key, and between the keys the playhead comes along.
void AnimationWorkspace::press_row(OpenAnimation& a, const KeyRow& row, float x) {
    const auto choose_target = [&] {
        if (row.kind == KeyRow::Kind::joint && row.joint >= 0) a.joint = row.joint;
        if (row.kind == KeyRow::Kind::effector) a.effector = row.target;
    };
    if (x < rows_.at.x) {
        choose_target();
        return a.keys.choose(row);
    }
    std::optional<float> hit;
    for (const float time : row.times) {
        if (std::abs(rows_.at.x + time / rows_.duration * rows_.width - x) <= points(6)) hit = time;
    }
    if (!hit) {
        a.keys.choose(row);
        a.drag.playhead = true;
        return;
    }
    if (!a.keys.is(row) || !ImGui::GetIO().KeyShift) a.keys.choose(row);
    a.keys.times.insert(*hit);
    choose_target();
    a.drag = {row.can_move(), false, (x - rows_.at.x) / rows_.width * rows_.duration, 0};
}

void AnimationWorkspace::move_chosen(OpenAnimation& a, float offset) {
    const State s = a.state();
    Array operations = move_keys(*s, a.layer, a.keys, offset);
    if (operations.empty() || !edit(a, "move keys", std::format("move:{}:{}", static_cast<int>(*a.keys.row), a.keys.target), std::move(operations))) {
        a.drag.keys = false;
        return;
    }
    // They stay chosen where they are now, which the engine says.
    const State now = a.state();
    const auto rows = key_rows(*now, a.layer);
    const auto row = std::ranges::find_if(rows, [&](const KeyRow& r) { return a.keys.is(r); });
    std::set<float> moved;
    for (const float time : a.keys.times) {
        if (row == rows.end() || row->times.empty()) break;
        const float wanted = std::max(0.f, time + offset);
        moved.insert(*std::ranges::min_element(row->times, {}, [&](float t) { return std::abs(t - wanted); }));
    }
    a.keys.times = std::move(moved);
}

ImVec2 AnimationWorkspace::place_of(std::size_t row, float time) const {
    return {rows_.at.x + time / rows_.duration * rows_.width, rows_.at.y + (static_cast<float>(row) + 0.5f) * rows_.height};
}

void AnimationWorkspace::draw_key_menu(OpenAnimation& a) {
    if (!ImGui::BeginPopup("##keyMenu")) return;
    if (ImGui::MenuItem("Delete selected keys")) remove_chosen();
    const State s = a.state();
    const auto remove = [&](const char* item, const char* label) {
        if (!ImGui::MenuItem(item)) return;
        if (Array operations = remove_track(*s, a.layer, a.keys); !operations.empty()) edit(a, label, {}, std::move(operations));
        a.keys.clear();
    };
    if (a.keys.row == KeyRow::Kind::joint) {
        for (const char* const easing : kEasings) {
            if (!ImGui::MenuItem((std::string("Easing ") + easing).c_str())) continue;
            if (Array operations = ease_keys(*s, a.layer, a.keys, easing); !operations.empty()) edit(a, std::string("easing ") + easing, {}, std::move(operations));
        }
        remove("Remove track", "remove track");
    } else if (a.keys.row == KeyRow::Kind::shape) {
        remove("Remove shape key track", "remove shape key track");
    }
    ImGui::EndPopup();
}

void AnimationWorkspace::remove_chosen() {
    OpenAnimation* const a = active();
    if (!a || !a->keys.row || a->keys.times.empty()) return;
    const State s = a->state();
    a->layer_name(*s);
    Array operations = remove_keys(*s, a->layer, a->keys);
    const char* const label = a->keys.row == KeyRow::Kind::effector ? "delete effector keys"
                              : a->keys.row == KeyRow::Kind::shape  ? "delete shape key keys"
                              : a->keys.row == KeyRow::Kind::weight ? "delete weight keys"
                                                                    : "delete keys";
    if (!operations.empty()) edit(*a, label, {}, std::move(operations));
    a->keys.times.clear();
}

}  // namespace mason::editor
