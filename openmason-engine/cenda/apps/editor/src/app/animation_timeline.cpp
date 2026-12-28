// The timeline of the Animation workspace: the transport, and the keys of the chosen layer row by row.
#include "app/animation_workspace.hpp"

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

// The next button goes beside the last one, when it fits there.
void beside(const char* label) {
    const float end = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
    if (end < ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x) ImGui::SameLine();
}

}  // namespace

void AnimationWorkspace::draw_timeline(OpenAnimation& a) {
    const State s = a.state();
    draw_transport(a, *s);
    draw_rows(a, *s);
}

void AnimationWorkspace::draw_transport(OpenAnimation& a, const AnimationState& s) {
    if (ImGui::Button("|<")) {
        a.player.playing = false;
        a.player.seek(0.f);
    }
    ImGui::SameLine();
    if (ImGui::Button(a.player.playing ? "Pause###play" : "Play###play")) toggle_play();
    ImGui::SameLine();
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("<")) a.player.step(-1);
    ImGui::SameLine();
    if (ImGui::Button(">")) a.player.step(1);
    ImGui::PopItemFlag();
    ImGui::SameLine();
    if (ImGui::Button(">|")) {
        a.player.playing = false;
        a.player.seek(s.duration);
    }
    ImGui::SameLine();
    float time = a.player.time();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.f);
    if (ImGui::DragFloat("##time", &time, 0.005f, 0.f, s.duration, "%.3f s")) {
        a.player.playing = false;
        a.player.seek(time);
    }
    time = a.player.time();
    ImGui::SameLine();
    const std::string frame = std::format("frame {} / {}", std::lround(time * s.fps), std::lround(s.duration * s.fps));
    ImGui::TextDisabled("%s", frame.c_str());
    beside("Key");
    if (ImGui::Button("Key")) key_joint();
    help("Keys the chosen joint on the chosen layer, where it is now (K)");
    beside("FK Only");
    ImGui::Checkbox("FK Only", &a.player.joints_only);
    help("The layers without the control rig. What is baked has it");
    if (!s.root_joint.empty()) {
        beside("In Place");
        ImGui::Checkbox("In Place", &a.player.in_place);
        help("Without the way of the root motion");
    }
    ImGui::SameLine();
    const std::string layer = std::format("Layer {}", a.layer_name(s));
    ImGui::TextDisabled("%s", layer.c_str());
}

void AnimationWorkspace::draw_rows(OpenAnimation& a, const AnimationState& s) {
    a.layer_name(s);
    const auto rows = key_rows(s, a.layer);
    const float names_column = ImGui::GetFontSize() * 12.f;
    const float row_height = ImGui::GetTextLineHeight() + 4.f;
    const float ruler_height = row_height;
    if (!ImGui::BeginChild("##rows", ImVec2{}, true)) {
        ImGui::EndChild();
        return;
    }

    const ImVec2 outer = ImGui::GetCursorScreenPos();
    const float left = outer.x;
    const float available = ImGui::GetContentRegionAvail().x;
    const float track_x = left + names_column;
    const float track_width = std::max(40.f, available - names_column - 8.f);
    rows_.at = {track_x, outer.y + ruler_height};
    rows_.width = track_width;
    rows_.height = row_height;
    rows_.duration = std::max(1e-3f, s.duration);
    const auto time_at = [&](float x) { return (x - rows_.at.x) / rows_.width * rows_.duration; };

    ImDrawList* const outer_draw = ImGui::GetWindowDrawList();
    outer_draw->AddRectFilled({track_x, outer.y}, {track_x + track_width, outer.y + ruler_height}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    const long frames = std::lround(rows_.duration * s.fps);
    const long step = std::max(1L, static_cast<long>(std::ceil(static_cast<float>(frames) / (track_width / 40.f))));
    for (long f = 0; f <= frames; f += step) {
        const float share = frames > 0 ? static_cast<float>(f) / static_cast<float>(frames) : 0.f;
        const float x = track_x + share * track_width;
        outer_draw->AddLine({x, outer.y + ruler_height - 6.f}, {x, outer.y + ruler_height}, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        const std::string number = std::to_string(f);
        const float end = track_x + track_width + 8.f - ImGui::CalcTextSize(number.c_str()).x;
        outer_draw->AddText({std::min(x + 2.f, end), outer.y + 1.f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), number.c_str());
    }
    ImGui::SetCursorScreenPos({track_x, outer.y});
    ImGui::InvisibleButton("##ruler", {track_width, ruler_height});
    if (ImGui::IsItemActive()) {
        a.player.playing = false;
        a.player.seek_frame(time_at(ImGui::GetIO().MousePos.x));
    }
    const float playhead_x = rows_.at.x + a.player.time() / rows_.duration * rows_.width;
    outer_draw->AddLine({playhead_x, outer.y}, {playhead_x, outer.y + ruler_height}, ImGui::GetColorU32(tone(Tone::error)), 2.f);

    ImGui::SetCursorScreenPos({left, outer.y + ruler_height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    const bool keys_visible = ImGui::BeginChild("##keys", ImVec2{}, false);
    if (keys_visible) {
        ImDrawList* const draw = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        rows_.at = {track_x, origin.y};
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        bool open_menu = false;
        const auto hit_key = [&](const KeyRow& row) -> std::optional<float> {
            std::optional<float> hit;
            float nearest = 6.f;  // also beside the first and the last frame
            for (const float time : row.times) {
                const float distance = std::abs(track_x + time / rows_.duration * rows_.width - mouse.x);
                if (distance <= nearest) {
                    nearest = distance;
                    hit = time;
                }
            }
            return hit;
        };
        const auto select_row = [&](const KeyRow& row) {
            a.keys.choose(row);
            if (row.kind == KeyRow::Kind::joint && row.joint >= 0) a.joint = row.joint;
            if (row.kind == KeyRow::Kind::effector) a.effector = row.target;
        };
        const auto select_key = [&](const KeyRow& row, float time) {
            if (!a.keys.is(row) || !ImGui::GetIO().KeyShift) a.keys.choose(row);
            a.keys.times.insert(time);
            if (row.kind == KeyRow::Kind::joint && row.joint >= 0) a.joint = row.joint;
            if (row.kind == KeyRow::Kind::effector) a.effector = row.target;
        };

        for (std::size_t i = 0; i < rows.size(); ++i) {
            const KeyRow& row = rows[i];
            ImGui::PushID(static_cast<int>(i));
            const float y = origin.y + static_cast<float>(i) * row_height;
            const bool joint_row = row.kind == KeyRow::Kind::joint;
            const bool shape_row = row.kind == KeyRow::Kind::shape;
            const bool header = a.keys.is(row) || (joint_row && row.joint >= 0 && row.joint == a.joint);
            if (header) draw->AddRectFilled({left, y}, {track_x + track_width, y + row_height}, ImGui::GetColorU32(ImGuiCol_Header));
            const bool plain = joint_row || shape_row;
            draw->PushClipRect({left, y}, {track_x, y + row_height}, true);
            draw->AddText({left + (plain ? 10.f : 2.f), y + 2.f}, ImGui::GetColorU32(plain ? ImGuiCol_Text : ImGuiCol_TextDisabled), row.label.c_str());
            draw->PopClipRect();
            draw->AddLine({track_x, y + row_height}, {track_x + track_width, y + row_height}, ImGui::GetColorU32(ImGuiCol_Separator));
            for (const float time : row.times) {
                const float x = track_x + time / rows_.duration * track_width;
                const float middle = y + row_height * 0.5f;
                const bool chosen = a.keys.is(row) && a.keys.times.contains(time);
                const bool dim = !joint_row && !shape_row;
                draw->AddQuadFilled({x, middle - 5.f}, {x + 5.f, middle}, {x, middle + 5.f}, {x - 5.f, middle},
                                    ImGui::GetColorU32(chosen ? ImGuiCol_CheckMark : ImGuiCol_Text, dim ? 0.7f : 1.f));
            }
            ImGui::SetCursorScreenPos({left, y});
            ImGui::InvisibleButton("##row", {names_column + track_width, row_height}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                a.drag.keys = false;
                a.drag.playhead = false;
                if (const auto hit = hit_key(row)) {
                    select_key(row, *hit);
                    if (row.can_move()) {
                        a.drag.keys = true;
                        a.drag.from = time_at(mouse.x);
                        a.drag.moved = 0.f;
                    }
                } else if (mouse.x < track_x) {
                    select_row(row);
                } else {
                    a.keys.choose(row);
                    a.drag.playhead = true;
                }
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                const auto hit = hit_key(row);
                if (hit) {
                    if (!a.keys.is(row) || !a.keys.times.contains(*hit)) select_key(row, *hit);
                } else if (!a.keys.is(row)) {
                    a.keys.choose(row);
                }
                if (joint_row || shape_row) open_menu = true;
            }
            ImGui::PopID();
        }

        if (a.drag.keys) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const float offset = std::round((time_at(mouse.x) - a.drag.from) * s.fps) / s.fps;
                if (offset != a.drag.moved) {
                    const float difference = offset - a.drag.moved;
                    const std::set<float> old = a.keys.times;
                    Array operations = move_keys(s, a.layer, a.keys, difference);
                    if (operations.empty()) {
                        a.drag.keys = false;
                    } else if (!edit(a, "Move Keys", "move:" + a.keys.target, std::move(operations))) {
                        a.drag.keys = false;
                    } else {
                        const State now = a.state();
                        a.layer_name(*now);
                        const auto changed = key_rows(*now, a.layer);
                        const auto same = std::ranges::find_if(changed, [&](const KeyRow& row) { return a.keys.is(row); });
                        if (same != changed.end()) {
                            std::set<float> moved;
                            for (const float time : old) {
                                if (same->times.empty()) break;
                                const float wanted = std::max(0.f, time + difference);
                                float nearest = same->times.front();
                                for (const float candidate : same->times) {
                                    if (std::abs(candidate - wanted) < std::abs(nearest - wanted)) nearest = candidate;
                                }
                                moved.insert(nearest);
                            }
                            a.keys.times = std::move(moved);
                        }
                        a.drag.moved = offset;
                    }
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

        ImGui::SetCursorScreenPos({left, origin.y + static_cast<float>(rows.size()) * row_height});
        ImGui::Dummy(ImVec2{1.f, 1.f});
        const float row_playhead_x = rows_.at.x + a.player.time() / rows_.duration * rows_.width;
        draw->AddLine({row_playhead_x, origin.y}, {row_playhead_x, origin.y + static_cast<float>(rows.size()) * row_height}, ImGui::GetColorU32(tone(Tone::error)), 2.f);
        if (open_menu) ImGui::OpenPopup("##key-menu");
        draw_key_menu(a, s);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

ImVec2 AnimationWorkspace::place_of(std::size_t row, float time) const {
    return {rows_.at.x + time / rows_.duration * rows_.width, rows_.at.y + (static_cast<float>(row) + 0.5f) * rows_.height};
}

void AnimationWorkspace::draw_key_menu(OpenAnimation& a, const AnimationState& s) {
    if (!ImGui::BeginPopup("##key-menu")) return;
    const bool has_times = !a.keys.times.empty();
    ImGui::BeginDisabled(!has_times);
    if (ImGui::MenuItem("Delete Keys")) remove_chosen();
    ImGui::EndDisabled();
    if (a.keys.row == KeyRow::Kind::joint) {
        ImGui::Separator();
        constexpr const char* labels[] = {"Linear", "Ease In", "Ease Out", "Ease In Out", "Step"};
        for (std::size_t i = 0; i < std::size(labels); ++i) {
            ImGui::BeginDisabled(!has_times);
            if (ImGui::MenuItem(labels[i])) {
                Array operations = ease_keys(s, a.layer, a.keys, kEasings[i]);
                if (!operations.empty()) edit(a, "Easing", {}, std::move(operations));
            }
            ImGui::EndDisabled();
        }
    }
    if (a.keys.row == KeyRow::Kind::joint || a.keys.row == KeyRow::Kind::shape) {
        ImGui::Separator();
        if (ImGui::MenuItem("Remove Track")) {
            Array operations = remove_track(s, a.layer, a.keys);
            if (!operations.empty() && edit(a, "Remove Track", {}, std::move(operations))) a.keys.clear();
        }
    }
    ImGui::EndPopup();
}

void AnimationWorkspace::remove_chosen() {
    OpenAnimation* const a = active();
    if (!a || !a->keys.row || a->keys.times.empty()) return;
    const State s = a->state();
    a->layer_name(*s);
    Array operations = remove_keys(*s, a->layer, a->keys);
    if (!operations.empty() && edit(*a, "Delete Keys", {}, std::move(operations))) a->keys.times.clear();
}

}  // namespace mason::editor
