#include "app/asset/object_picker.hpp"

#include "app/cards.hpp"
#include "app/ui.hpp"
#include "view/gl.hpp"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace mason::editor::assetui {

namespace {

constexpr float kRecentTile = 30, kIcon = 22;
constexpr ImGuiTableFlags kIdTable = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;

// The window somebody asks in, also from a menu or a child of it.
ImGuiID asking() { return ImGui::GetCurrentWindow()->RootWindowPopupTree->ID; }

void open_if_asked(ImGuiID& asked, const char* popup) {
    if (asked == 0 || asked != asking()) return;
    ImGui::OpenPopup(popup);
    asked = 0;
}

void tooltip(const std::string& text) {
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}
void gap(float height) { ImGui::Dummy({0, points(height)}); }

struct Sharp {
    Sharp() { call(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest); }
    ~Sharp() { call(ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear); }
    Sharp(const Sharp&) = delete;
    Sharp& operator=(const Sharp&) = delete;

private:
    static void call(ImDrawCallback c) {
        if (c) ImGui::GetWindowDrawList()->AddCallback(c, nullptr);
    }
};

std::string local_name(const std::string& id) { return id.substr(id.find(':') + 1); }  // all of it without one

std::string initial(const std::string& id) {
    const std::string local = local_name(id);
    return local.empty() ? "?" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(local.front()))));
}

std::string trimmed(const std::string& s) {
    const std::size_t from = s.find_first_not_of(" \t");
    return from == std::string::npos ? "" : s.substr(from, s.find_last_not_of(" \t") - from + 1);
}

void head_of(std::initializer_list<const char*> columns) {
    for (const char* c : columns) ImGui::TableSetupColumn(c);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
}

void row_of(std::initializer_list<std::string_view> cells) {
    ImGui::TableNextRow();
    for (const std::string_view cell : cells) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(cell.data(), cell.data() + cell.size());
    }
}

void close_button() {
    if (DialogButtons().close()) ImGui::CloseCurrentPopup();
}

}  // namespace

// --- Pictures ---

ObjectIcons::~ObjectIcons() {
    forget();
    for (const auto& [frame, texture] : retired_) glDeleteTextures(1, &texture);
}

void ObjectIcons::forget() {
    for (const auto& [picture, texture] : textures_) retired_.emplace_back(ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0, texture);
    textures_.clear();
}

ImTextureID ObjectIcons::of(std::string_view ref) {
    const auto picture = objects_.picture(ref);
    if (std::exchange(revision_, objects_.revision()) != objects_.revision()) forget();
    std::erase_if(retired_, [now = ImGui::GetFrameCount()](const auto& r) {
        if (r.first == now) return false;
        glDeleteTextures(1, &r.second);
        return true;
    });
    if (!picture) return 0;
    const auto [it, fresh] = textures_.try_emplace(picture.get(), 0u);
    if (fresh) {
        glGenTextures(1, &it->second);
        glBindTexture(GL_TEXTURE_2D, it->second);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture->width, picture->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture->pixels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    return it->second;
}

void sharp_image(ImTextureID picture, float size) {
    const Sharp sharp;
    ImGui::Image(picture, {points(size), points(size)});
}
bool sharp_button(const char* id, ImTextureID picture, float size) {
    const Sharp sharp;
    return ImGui::ImageButton(id, picture, {points(size), points(size)});
}

// --- Picking an object ---

void ObjectPicker::open(std::string key, std::string title) {
    key_ = std::move(key);
    title_ = std::move(title);
    filter_.clear();
    ask_ = asking();
    shut_ = false;
    focus_ = true;
}

std::optional<std::string> ObjectPicker::picked(const std::string& key) {
    if (!answer_ || answer_->first != key) return std::nullopt;
    std::string value = std::move(answer_->second);
    answer_.reset();
    return value;
}

void ObjectPicker::forget() {
    key_.clear();
    answer_.reset();
    ask_ = 0;
    shut_ = true;
}

void ObjectPicker::choose(const std::string& value) {
    answer_.emplace(key_, value);
    recents_.used(value);
    ImGui::CloseCurrentPopup();
}

void ObjectPicker::draw() {
    const std::string name = title_ + kPopup;
    open_if_asked(ask_, name.c_str());
    const bool shut = std::exchange(shut_, false);
    if (!begin_dialog(name.c_str(), 560)) return;
    if (shut) {
        ImGui::CloseCurrentPopup();
        return end_dialog();
    }
    search_row();
    recent_row();
    gap(2);
    const std::vector<Row> found = rows();
    table(found);
    buttons(found);
    end_dialog();
}

void ObjectPicker::search_row() {
    if (std::exchange(focus_, false)) ImGui::SetKeyboardFocusHere();
    std::vector<std::string> types{"All"};
    for (const NumericIds* n : objects_.known().numeric_ids.all()) types.push_back(n->title);
    for (const ObjectGroups* g : objects_.known().object_groups.all()) types.push_back(g->title);
    // As much room as the buttons need.
    const ImGuiStyle& style = ImGui::GetStyle();
    float width = style.ItemSpacing.x * static_cast<float>(types.size());
    for (const std::string& t : types) width += ImGui::CalcTextSize(t.c_str()).x + style.FramePadding.x * 2 + points(2);
    ImGui::SetNextItemWidth(std::max(points(140), ImGui::GetContentRegionAvail().x - width));
    ImGui::InputTextWithHint("##picker_filter", "Search by name or objectId...", &filter_);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(10));
    for (std::size_t i = 0; i < types.size(); ++i) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, type_ == i ? ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive) : ImVec4());
        if (ImGui::Button(types[i].c_str())) type_ = i;
        ImGui::PopStyleColor();
    }
    ImGui::PopStyleVar();
}

void ObjectPicker::recent_row() {
    const std::vector<std::string> recents = recents_.all();
    if (recents.empty()) return;
    ImGui::TextDisabled("Recent");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {points(4), points(4)});
    const float room = ImGui::GetContentRegionAvail().x, tile = points(kRecentTile + 8);
    float used = 0;
    for (std::size_t i = 0; i < recents.size() && (i == 0 || used + tile <= room); ++i) {
        const std::string& id = recents[i];
        if (i > 0) ImGui::SameLine();
        used += tile;
        ImGui::PushID(("recent_" + std::to_string(i)).c_str());
        const ImTextureID icon = icons_.of(id);
        const bool pressed = icon ? sharp_button("##ric", icon, kRecentTile) : ImGui::Button(initial(id).c_str(), {tile, tile});
        tooltip(objects_.describe(id));
        if (pressed) choose(id);
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
}

std::vector<ObjectPicker::Row> ObjectPicker::rows() const {
    const auto numbers = objects_.known().numeric_ids.all();
    const auto kinds = objects_.known().object_groups.all();
    std::vector<Row> all;
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        if (type_ != 0 && type_ != 1 + numbers.size() + i) continue;
        for (const std::string& name : objects_.groups(*kinds[i])) {
            const std::size_t n = objects_.members(*kinds[i], name).size();
            all.push_back({kinds[i]->prefix + name, "Any " + asset::ObjectIndex::group_name(name) + " (" + std::to_string(n) + ")", kinds[i]->label});
        }
    }
    if (type_ <= numbers.size()) {
        const NumericIds* const only = type_ == 0 ? nullptr : numbers[type_ - 1];
        for (const asset::ObjectIndex::Object& o : objects_.all()) {
            if (only ? o.file_type == only->file_type && o.type == only->type : objects_.can_be_picked(o)) all.push_back({o.id, o.name, o.type});
        }
    }
    const std::string wanted = lower(trimmed(filter_));
    if (wanted.empty()) return all;
    // Those that begin so come first.
    std::vector<Row> found, inside;
    for (Row& r : all) {
        const std::string id = lower(r.value), name = lower(r.name);
        if (local_name(id).starts_with(wanted) || name.starts_with(wanted)) found.push_back(std::move(r));
        else if (id.contains(wanted) || name.contains(wanted)) inside.push_back(std::move(r));
    }
    std::ranges::move(inside, std::back_inserter(found));
    return found;
}

void ObjectPicker::table(const std::vector<Row>& rows) {
    if (!ImGui::BeginTable("##picker_table", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY, {0, points(380)})) return;
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    ImGui::TableSetupColumn("Object ID", ImGuiTableColumnFlags_WidthStretch, 0.45f);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed);  // Java's width for it ends up as an id
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    const float icon = points(kIcon);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        ImGui::TableNextRow(0, points(kIcon + 6));
        ImGui::TableSetColumnIndex(0);
        const ImTextureID picture = ImGui::IsRectVisible({icon, icon}) ? icons_.of(r.value) : 0;  // hundreds are not read at once
        if (picture) sharp_image(picture, kIcon);
        else ImGui::Dummy({icon, icon});
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (icon - ImGui::GetTextLineHeight()) / 2);
        if (ImGui::Selectable((r.name + "##row_" + std::to_string(i)).c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) choose(r.value);
        if (objects_.group_of(r.value)) tooltip(objects_.describe(r.value));
        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("%s", r.value.c_str());
        ImGui::TableSetColumnIndex(2);
        ImGui::TextDisabled("%s", r.type.c_str());
    }
    ImGui::EndTable();
}

void ObjectPicker::buttons(const std::vector<Row>& rows) {
    DialogButtons b;
    // Enter takes the first one, also while somebody types.
    if (b.primary("Select", !rows.empty(), DialogButtons::Enter::while_typing)) return choose(rows.front().value);
    if (b.plain("Clear Slot")) {
        answer_.emplace(key_, "");
        ImGui::CloseCurrentPopup();
    }
    if (b.cancel()) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    ImGui::TextDisabled("  %zu%s - Enter picks the top match", rows.size(), rows.size() == 1 ? " entry" : " entries");
}

// --- Lists of ids ---

void IdPopups::show_taken(std::string_view file_type, std::string_view type) {
    const NumericIds* const n = objects_.numbers_of(file_type, type);
    title_ = n ? n->title : "(none)";
    taken_ = n ? objects_.taken(*n) : std::vector<asset::ObjectIndex::Taken>{};
    next_ = n ? objects_.next_free(*n) : -1;
    open_taken_ = asking();
}

void IdPopups::show_ids(const AssetContainer& c) {
    objects_.refresh();
    ids_.clear();
    for (const asset::ObjectIndex::Object& o : objects_.all()) {
        if (o.file_type == c.id) ids_.push_back({o.id, o.name, o.type});
    }
    ids_name_ = c.name;
    ids_title_ = c.id_list;
    open_ids_ = asking();
}

void IdPopups::ask(asset::ObjectIndex::Taken holder, std::function<void()> then) {
    holder_ = std::move(holder);
    then_ = std::move(then);
    understood_ = false;
    open_conflict_ = asking();
}

void IdPopups::forget() {
    holder_.reset();  // the question closes itself without one
    then_ = nullptr;
    open_conflict_ = 0;
}

void IdPopups::draw() {
    draw_taken();
    draw_ids();
    draw_conflict();
}

void IdPopups::draw_taken() {
    open_if_asked(open_taken_, kTaken);
    if (!begin_dialog(kTaken, 460)) return;
    ImGui::Text("Domain: %s", title_.c_str());
    ImGui::Text("Registered: %zu", taken_.size());
    if (next_ >= 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("   |   Next free: %d", next_);
    }
    ImGui::Separator();
    if (ImGui::BeginTable("##taken_table", 3, kIdTable, {0, points(380)})) {
        head_of({"ID", "Object ID", "Name"});
        for (const asset::ObjectIndex::Taken& t : taken_) row_of({std::to_string(t.number), t.object, t.name});
        ImGui::EndTable();
    }
    close_button();
    end_dialog();
}

void IdPopups::draw_ids() {
    std::string titled = ids_title_;
    if (!titled.empty()) titled.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(titled.front())));
    const std::string name = "Registered " + ids_name_ + " " + titled + kIds;
    open_if_asked(open_ids_, name.c_str());
    if (!begin_dialog(name.c_str(), 460)) return;
    ImGui::Text("Registered %s %s: %zu", ids_name_.c_str(), ids_title_.c_str(), ids_.size());
    ImGui::TextDisabled("Object IDs already in use: pick a unique one for new %s.", ids_title_.c_str());
    ImGui::Separator();
    if (ImGui::BeginTable("##index_table", 3, kIdTable, {0, points(340)})) {
        head_of({"Object ID", "Name", "Type"});
        if (ids_.empty()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("(none found)");
        }
        for (const auto& [id, object, type] : ids_) row_of({id, object, type});
        ImGui::EndTable();
    }
    close_button();
    end_dialog();
}

void IdPopups::draw_conflict() {
    open_if_asked(open_conflict_, kConflict);
    if (!begin_dialog(kConflict, 480)) return;
    std::function<void()> confirmed;
    if (!holder_) {
        ImGui::CloseCurrentPopup();
        return end_dialog();
    }
    ImGui::Text("Numeric ID %d is already taken by:", holder_->number);
    ImGui::BulletText("%s  (%s)", holder_->object.c_str(), holder_->name.c_str());
    gap(6);
    ImGui::TextWrapped("%s", holder_->warning.empty() ? "Saving with this ID makes two objects share a number, and which one counts depends on the order they are loaded in." : holder_->warning.c_str());
    gap(8);
    ImGui::Checkbox("I understand - override anyway", &understood_);
    gap(8);
    if (!understood_) toned_text(Tone::error, "  Tick the box above to enable Override.");
    DialogButtons b;
    const bool override_it = b.danger("Override", understood_), leave = b.cancel();
    if (override_it) confirmed = std::exchange(then_, nullptr);
    if (override_it || leave) {
        ImGui::CloseCurrentPopup();
        holder_.reset();
        then_ = nullptr;
    }
    end_dialog();
    if (confirmed) confirmed();
}

}  // namespace mason::editor::assetui
