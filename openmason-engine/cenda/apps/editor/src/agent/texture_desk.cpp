#include "agent/texture_desk.hpp"

#include <algorithm>

namespace mason::editor::agent {

using Texture = TextureDesk::Texture;

namespace {

Texture as_texture(const std::shared_ptr<Document>& d) { return std::static_pointer_cast<paint::TextureDocument>(d); }

TextureDesk& there(TextureDesk* desk) {
    if (!desk) throw Refusal("Texture editor not initialized");
    return *desk;
}

}  // namespace

Texture TextureDesk::front() {
    const auto& all = documents().all();
    const auto it = std::ranges::find(all, documents().active(), &std::shared_ptr<Document>::get);
    return it == all.end() ? nullptr : as_texture(*it);
}

// Somebody may have opened some meanwhile.
void TextureDesk::name_all() {
    std::erase_if(ids_, [](const auto& e) { return e.first.expired(); });
    for (const auto& d : documents().all()) {
        if (std::ranges::none_of(ids_, [&](const auto& e) { return e.first.lock() == d; })) ids_.emplace_back(as_texture(d), "t" + std::to_string(++opened_));
    }
}

std::string TextureDesk::id_of(const Texture& texture) {
    name_all();
    const auto it = std::ranges::find_if(ids_, [&](const auto& e) { return e.first.lock() == texture; });
    return it == ids_.end() ? "" : it->second;
}

Texture TextureDesk::find(std::string_view id) {
    for (const auto& d : documents().all()) {
        if (id_of(as_texture(d)) == id) return as_texture(d);
    }
    return nullptr;
}

Texture need_texture(TextureDesk* given, const std::optional<std::string>& id) {
    TextureDesk& desk = there(given);
    if (!id) {
        if (auto t = desk.front()) return t;
        throw Refusal("No texture is open in the texture editor — tex_open_editor (face_id, or width+height) or tex_load_project first");
    }
    if (auto t = desk.find(*id)) return t;
    std::string open;
    for (const auto& d : desk.documents().all()) open += (open.empty() ? "" : ", ") + desk.id_of(as_texture(d)) + " " + d->title();
    throw Refusal("No open texture document '" + *id + "' (open: " + (open.empty() ? "none" : open) + ") — see tex_editor_status");
}

Texture need_texture_to_edit(TextureDesk* desk, const std::optional<std::string>& id) {
    auto t = need_texture(desk, id);
    if (desk->busy()) throw Refusal("busy: somebody is painting in the texture editor — try again when it is done");
    if (t == desk->front()) desk->settle();
    return t;
}

bool step_texture(TextureDesk* desk, bool redo) {
    const auto t = need_texture_to_edit(desk, std::nullopt);
    return redo ? t->history().redo() : t->history().undo();
}

}  // namespace mason::editor::agent
