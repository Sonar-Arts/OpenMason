#include "app/schema_editor.hpp"

#include "app/cards.hpp"
#include "app/preference_rows.hpp"
#include "app/ui.hpp"

#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace mason::editor {

namespace {
using Type = Schema::Type;

std::string shown(const Value& v) {
    if (v.is_null()) return "(none)";
    return v.string() ? *v.string() : write_json(v);
}
}  // namespace

bool SchemaEditor::draw(const Schema& schema, Value& value) const {
    if (schema.type == Type::object) return rows(schema, value);
    return field(schema.title, schema, value);
}

bool SchemaEditor::rows(const Schema& schema, Value& value) const {
    bool changed = false;
    for (const auto& [name, property] : schema.properties) {
        const Value* existing = value.find(name);
        if (!existing && read_only) continue;
        Value v = existing ? *existing : property.defaults();
        if (field(name, property, v)) {
            value.set(name, std::move(v));
            changed = true;
        }
    }
    return changed;
}

bool SchemaEditor::field(const std::string& name, const Schema& schema, Value& value) const {
    const std::string& title = schema.title.empty() ? name : schema.title;
    ImGui::PushID(name.c_str());
    bool changed = false;
    const bool nested = schema.type == Type::object || (schema.type == Type::array && !schema.items.empty() &&
                                                        schema.items.front().type == Type::object);
    if (nested) {
        const bool open = ImGui::TreeNodeEx("##node", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", title.c_str());
        help(schema.description);
        if (open) {
            changed = widget(schema, value);
            ImGui::TreePop();
        }
    } else if (as_preferences) {
        if (is_path(schema)) ImGui::SetNextItemWidth(-1);
        else rows::begin(title, schema.description);
        changed = widget(schema, value);
    } else if (labels_right) {
        ImGui::BeginDisabled(read_only);
        changed = widget(schema, value, title + "##v");
        ImGui::EndDisabled();
        help(schema.description);
    } else {
        const float names = std::min(ImGui::GetFontSize() * 11, ImGui::GetContentRegionAvail().x * 0.45f);
        const float start = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title.c_str());
        help(schema.description);
        ImGui::SameLine(start + names);
        ImGui::SetNextItemWidth(-1);
        ImGui::BeginDisabled(read_only);
        changed = widget(schema, value);
        ImGui::EndDisabled();
    }
    ImGui::PopID();
    return changed && !read_only;
}

bool SchemaEditor::widget(const Schema& schema, Value& value, const std::string& label) const {
    const char* const id = label.c_str();
    if (!schema.choices.empty()) {
        bool changed = false;
        if (ImGui::BeginCombo(id, shown(value).c_str())) {
            if (schema.nullable && ImGui::Selectable("(none)", value.is_null())) value = {}, changed = true;
            for (const Value& c : schema.choices) {
                if (ImGui::Selectable(shown(c).c_str(), c == value)) value = c, changed = true;
            }
            ImGui::EndCombo();
        }
        return changed;
    }
    switch (schema.type) {
        case Type::boolean: {
            bool b = value.as_bool(false);
            if (!ImGui::Checkbox(id, &b)) return false;
            value = b;
            return true;
        }
        case Type::integer: {
            ImS64 n = value.as_integer(0);
            if (!ImGui::InputScalar(id, ImGuiDataType_S64, &n)) return false;
            constexpr double limit = 9e15;
            value = static_cast<std::int64_t>(std::clamp(static_cast<double>(n), std::ceil(std::max(schema.minimum, -limit)),
                                                         std::floor(std::min(schema.maximum, limit))));
            return true;
        }
        case Type::number: {
            double d = value.as_number(0);
            if (!ImGui::InputDouble(id, &d, 0, 0, "%.6g") || !std::isfinite(d)) return false;
            value = std::clamp(d, schema.minimum, schema.maximum);
            return true;
        }
        case Type::string: {
            std::string s = value.as_string();
            const bool path = is_path(schema) && pick;
            const float gap = ImGui::GetStyle().ItemSpacing.x, browse = as_preferences ? points(90) : ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2,
                        clear = as_preferences ? points(60) : 0;
            if (path) ImGui::SetNextItemWidth(std::max(points(as_preferences ? 120.f : 20.f), ImGui::GetContentRegionAvail().x - browse - gap - (clear > 0 ? clear + gap : 0)));
            bool changed = schema.format == "multiline" ? ImGui::InputTextMultiline(id, &s, {labels_right ? 0.f : -1.f, ImGui::GetFontSize() * 5})
                                                        : ImGui::InputTextWithHint(id, empty_path.c_str(), &s);
            // A picked path arrives in a later frame.
            static std::map<ImGuiID, std::shared_ptr<std::string>> picked;
            const ImGuiID slot_id = ImGui::GetID("picked");
            if (path) {
                ImGui::SameLine();
                if (ImGui::Button("Browse...", {browse, 0})) {
                    const auto slot = picked[slot_id] = std::make_shared<std::string>();
                    pick(schema.format == "folder", [slot](std::string p) { *slot = std::move(p); });
                }
                if (clear > 0) {
                    ImGui::SameLine();
                    if (ImGui::Button("Clear", {clear, 0})) s.clear(), changed = true;
                }
                if (const auto it = picked.find(slot_id); it != picked.end() && !it->second->empty()) {
                    s = *it->second;
                    picked.erase(it);
                    changed = true;
                }
            }
            if (changed) value = s;
            return changed;
        }
        case Type::array: {
            const Array* a = value.array();
            if (schema.format == "color" && a && (a->size() == 3 || a->size() == 4)) {
                float c[4] = {0, 0, 0, 1};
                for (std::size_t i = 0; i < a->size(); ++i) c[i] = static_cast<float>((*a)[i].as_number(0));
                if (!ImGui::ColorEdit4(id, c, a->size() == 3 ? ImGuiColorEditFlags_NoAlpha : 0)) return false;
                Array out;
                for (std::size_t i = 0; i < a->size(); ++i) out.push_back(c[i]);
                value = std::move(out);
                return true;
            }
            if (schema.items.empty()) break;
            bool changed = false;
            Array list = a ? *a : Array{};
            std::size_t gone = list.size();
            for (std::size_t i = 0; i < list.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (!read_only) {
                    if (ImGui::SmallButton("Remove")) gone = i;
                    ImGui::SameLine();
                }
                if (schema.items.front().type == Type::object) ImGui::TextDisabled("%zu", i + 1), changed |= rows(schema.items.front(), list[i]);
                else changed |= widget(schema.items.front(), list[i]);
                ImGui::PopID();
            }
            if (gone < list.size()) list.erase(list.begin() + static_cast<std::ptrdiff_t>(gone)), changed = true;
            if (!read_only && ImGui::SmallButton("Add")) list.push_back(schema.items.front().defaults()), changed = true;
            if (list.empty() && read_only) ImGui::TextDisabled("None");
            if (changed) value = std::move(list);
            return changed;
        }
        case Type::object: return rows(schema, value);
        case Type::any: break;
    }
    // Something the schema does not describe further.
    ImGui::TextWrapped("%s", shown(value).c_str());
    return false;
}

}  // namespace mason::editor
