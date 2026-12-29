#include "uidoc/assets_in_use.hpp"

#include "core/log.hpp"
#include "json.hpp"
#include "omui.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

constexpr char kSeparator = '\0';

std::string_view sheet_of(std::string_view reference) { return reference.substr(0, reference.find('#')); }

const std::string* region_of(const author::SheetSkin& skin, std::string_view state) {
    if (state == "normal") return &skin.normal;
    const std::optional<std::string>& region = state == "hover" ? skin.hover : state == "pressed" ? skin.pressed : state == "disabled" ? skin.disabled : skin.focused;
    return region ? &*region : nullptr;
}

}  // namespace

author::Sources with_fallback(author::Sources first, const author::Sources& more) {
    for (const author::AssetSource& s : more) {
        if (std::ranges::find(first, s.name, &author::AssetSource::name) == first.end()) first.push_back(s);
    }
    return first;
}

AssetsInUse::AssetsInUse(ArchivePtr document, author::Sources sources, Containers containers) : sources_(std::move(sources)), containers_(std::move(containers)) {
    tables_.push_back(table_of(document));
}

AssetsInUse::AssetsInUse(std::shared_ptr<const author::SbuiArchive> exported, author::Sources sources, Containers containers)
    : sources_(std::move(sources)), containers_(std::move(containers)) {
    Table t{exported, {}, author::Resolver(*exported, sources_)};
    for (const author::SbuiRow& r : exported->manifest.rows) t.rows.emplace(r.dep.id, r.dep);
    tables_.push_back(std::make_shared<const Table>(std::move(t)));
}

AssetsInUse::TablePtr AssetsInUse::table_of(const ArchivePtr& document) const {
    Table t{document, {}, author::Resolver(*document, sources_)};
    for (const author::Dependency& d : document->dependencies.rows) t.rows.emplace(d.id, d);
    return std::make_shared<const Table>(std::move(t));
}

// --- Looking ----------------------------------------------------------------------------------------------------

// What a component asks for is only kept apart where its own table could answer something else.
std::string AssetsInUse::scoped(const std::string& component, const std::string& reference) const {
    const auto own = component.empty() ? component_tables_.end() : component_tables_.find(component);
    const std::string_view id = sheet_of(reference);
    if (own == component_tables_.end() || tables_.front()->rows.contains(id) || !own->second->rows.contains(id)) return reference;
    return component + kSeparator + reference;
}

std::vector<const AssetsInUse::Table*> AssetsInUse::order(const std::string& component) const {
    std::vector<const Table*> out{tables_.front().get()};
    const auto own = component_tables_.find(component);
    if (!component.empty() && own != component_tables_.end()) out.push_back(own->second.get());
    for (const TablePtr& t : tables_) if (std::ranges::find(out, t.get()) == out.end()) out.push_back(t.get());
    return out;
}

const std::optional<author::Asset>& AssetsInUse::resolve(const std::string& component, const std::string& id) {
    const std::string key = scoped(component, id);
    const auto it = resolved_.find(key);
    return it != resolved_.end() ? it->second : resolved_.emplace(key, resolve_now(component, id)).first->second;
}

std::optional<author::Asset> AssetsInUse::resolve_now(const std::string& component, const std::string& id) {
    for (const Table* t : order(component)) {
        if (!t->rows.contains(id)) continue;
        ui::Findings findings;
        std::optional<author::Asset> found = t->resolver.resolve(id, findings);
        report(resolution_findings_, findings.list);
        if (found) return found;
    }
    return std::nullopt;
}

ArchivePtr AssetsInUse::component(const std::string& id) {
    if (const auto it = components_.find(id); it != components_.end()) return it->second;
    ArchivePtr archive;
    if (const auto& asset = resolve({}, id)) {
        try {
            archive = std::make_shared<const author::Archive>(author::read_omui(asset->bytes.text()).archive);
            const TablePtr table = table_of(archive);
            tables_.push_back(table);
            component_tables_[id] = table;
            // The new table may have what was missed so far.
            std::erase_if(resolved_, [](const auto& r) { return !r.second; });
            std::erase_if(images_, [](const auto& i) { return i.second.is_null(); });
            std::erase_if(textures_, [](const auto& t) { return t.second == nullptr; });
            std::erase_if(typefaces_, [](const auto& t) { return t.second == nullptr; });
            revision_++;
        } catch (const std::exception& e) {
            log_warning("Component {} could not be read: {}", id, reason(e));
        }
    }
    return components_[id] = archive;
}

SheetPtr AssetsInUse::sheet(const std::string& id) {
    if (const auto it = sheets_.find(id); it != sheets_.end()) return it->second;
    SheetPtr sheet;
    if (const auto& asset = resolve({}, id)) {
        ui::Findings findings;
        if (const auto json = author::parse_json(asset->bytes.text(), id, findings)) {
            ui::RecordReader r(&*json, id, &findings);
            sheet = std::make_shared<const ui::Sheet>(ui::read_sheet(r));
        }
        if (sheet == nullptr || sheet->id.empty() || findings.has_errors()) {
            sheet = nullptr;
            log_warning("Style sheet {} could not be read: {}", id, findings.list.empty() ? "it has no id" : findings.list.front().message);
        }
    }
    return sheets_[id] = sheet;
}

std::optional<std::string> AssetsInUse::script(const std::string& id) {
    const auto& asset = resolve({}, id);
    if (!asset) return std::nullopt;
    if (asset->bytes.text().starts_with('\x1b')) {
        log_warning("Script {} is a binary chunk; only Lua source is accepted", id);
        return std::nullopt;
    }
    return asset->bytes.text();
}

author::DocumentSource AssetsInUse::source() {
    return {[this](const std::string& id) { return component(id); }, [this](const std::string& id) { return script(id); }};
}

// --- Pictures and fonts -------------------------------------------------------------------------------------------

TexturePtr AssetsInUse::texture(const std::string& component, const std::string& id) {
    const std::string key = scoped(component, id);
    if (const auto it = textures_.find(key); it != textures_.end()) return it->second;
    const auto& asset = resolve(component, id);
    return textures_[key] = asset ? texture_from(asset->bytes, containers_) : nullptr;
}

Typeface AssetsInUse::typeface(const std::string& component, const std::string& id) {
    const std::string key = scoped(component, id);
    if (const auto it = typefaces_.find(key); it != typefaces_.end()) return it->second;
    const auto& asset = resolve(component, id);
    return typefaces_[key] = asset ? typeface_of(asset->bytes) : nullptr;
}

ui::Value AssetsInUse::image(const std::string& component, const std::string& reference) {
    const std::string key = scoped(component, reference);
    if (const auto it = images_.find(key); it != images_.end()) return it->second;
    ui::Value image;
    if (const auto ref = author::parse_sprite_ref(reference)) {
        if (const auto sheet = sheet_in_use(component, ref->sheet)) image = sprite(*sheet, ref->name);
    } else if (const TexturePtr t = texture(component, reference)) {
        image = ui::Object{{"texture", t->image.address()}};  // all of it
    }
    return images_[key] = image;
}

const author::SpriteSheet* AssetsInUse::parsed(const std::string& id, const author::Asset& asset) {
    const auto [it, added] = parsed_.try_emplace(asset.sha256);
    if (added) {
        ui::Findings findings;
        it->second = author::read_sprites(asset.bytes.text(), id, findings);
        if (findings.has_errors()) it->second.reset();
        std::erase_if(findings.list, [](const ui::Finding& f) { return !f.is_error(); });
        report(sprite_findings_, findings.list);
    }
    return it->second ? &*it->second : nullptr;
}

const author::SpriteSheet* AssetsInUse::sprites(const std::string& sheet) {
    const auto& asset = resolve({}, sheet);
    return asset ? parsed(sheet, *asset) : nullptr;
}

std::optional<std::pair<double, double>> AssetsInUse::pivot(const std::string& reference) {
    const auto ref = author::parse_sprite_ref(reference);
    const author::SpriteSheet* sheet = ref ? sprites(ref->sheet) : nullptr;
    if (sheet == nullptr) return std::nullopt;
    const author::SheetSkin* skin = sheet->skin(ref->name);
    const author::SheetSprite* sprite = sheet->sprite(skin == nullptr ? ref->name : skin->normal);
    return sprite == nullptr ? std::nullopt : std::optional(std::pair(sprite->pivot_x, sprite->pivot_y));
}

// A sheet with the texture it draws from now.
std::shared_ptr<AssetsInUse::SheetInUse> AssetsInUse::sheet_in_use(const std::string& component, const std::string& id) {
    const auto& asset = resolve(component, id);
    const author::SpriteSheet* sheet = asset ? parsed(id, *asset) : nullptr;
    if (sheet == nullptr) return nullptr;
    const std::string content = asset->sha256;
    const auto tables = order(component);
    const author::SpriteBinding bound = author::sprite_binding(id, &sheet->texture, [&](const std::string& row) -> const author::Dependency* {
        for (const Table* t : tables) if (const auto it = t->rows.find(row); it != t->rows.end()) return &it->second;
        return nullptr;
    });
    using Severity = ui::Finding::Severity;
    const bool fatal = bound.texture.empty();
    if (!bound.problem.empty()) report(sprite_findings_, {{fatal ? Severity::kError : Severity::kWarning, "UNRESOLVED_REFERENCE", id, "", bound.problem}});
    if (fatal) return nullptr;
    const TexturePtr t = texture(component, bound.texture);
    if (t == nullptr) {
        report(sprite_findings_, {{Severity::kError, "UNRESOLVED_REFERENCE", id, "", "Texture '" + bound.texture + "' of sprite sheet '" + id + "' does not resolve"}});
        return nullptr;
    }
    auto& known = sheets_in_use_[content + "|" + ui::number_text(t->image.address())];
    if (known == nullptr) {
        known = std::make_shared<SheetInUse>(SheetInUse{id, *sheet, t, author::check_sprites(*sheet, t->width, t->height, id), {}});
        report(sprite_findings_, known->check.findings.list);
    }
    return known;
}

ui::Value AssetsInUse::sprite(SheetInUse& s, const std::string& name) {
    const auto [it, added] = s.images.try_emplace(name);
    if (!added) return it->second;
    const auto region = [&](const std::string& of) -> ui::Value {
        const author::SheetSprite* sprite = s.sheet.sprite(of);
        if (sprite == nullptr || std::ranges::binary_search(s.check.regions, of)) return {};
        ui::Object fields = *author::write_sprite(*sprite, ui::Form::kFull).object();
        fields.emplace_back("sliceUsable", !std::ranges::binary_search(s.check.slices, of));
        return fields;
    };
    ui::Object regions;
    if (ui::Value plain = region(name); !plain.is_null()) {
        regions.emplace_back("normal", std::move(plain));
    } else if (const author::SheetSkin* skin = s.sheet.skin(name)) {
        for (const char* state : {"normal", "hover", "pressed", "disabled", "focused"}) {
            const std::string* of = region_of(*skin, state);
            ui::Value r = of == nullptr ? ui::Value() : region(*of);
            if (!r.is_null()) regions.emplace_back(state, std::move(r));
            else if (regions.empty()) return {};  // a skin draws at least its normal state
        }
    } else {
        if (s.sheet.sprite(name) == nullptr) {
            report(sprite_findings_, {{ui::Finding::Severity::kError, "UNKNOWN_SPRITE", s.id, "", "Sprite sheet '" + s.id + "' has no sprite or skin '" + name + "'"}});
        }
        return {};
    }
    return it->second = ui::Object{{"texture", s.texture->image.address()}, {"regions", std::move(regions)}};
}

// --- What changes, and what is wrong ---------------------------------------------------------------------------------

std::vector<ui::Finding> AssetsInUse::findings() const {
    std::vector<ui::Finding> out = resolution_findings_;
    out.insert(out.end(), sprite_findings_.begin(), sprite_findings_.end());
    return out;
}

std::vector<ui::Finding> AssetsInUse::check() {
    const Table& t = *tables_.front();
    ui::Findings findings;
    for (const auto& [id, row] : t.rows) resolved_.try_emplace(id, t.resolver.resolve(id, findings));
    report(resolution_findings_, findings.list);
    return std::move(findings.list);
}

std::vector<std::string> AssetsInUse::refresh() {
    std::vector<std::string> changed;
    resolution_findings_.clear();
    for (auto& [key, asset] : resolved_) {
        const std::size_t split = key.find(kSeparator);
        std::optional<author::Asset> now = split == std::string::npos ? resolve_now({}, key) : resolve_now(key.substr(0, split), key.substr(split + 1));
        const auto sha = [](const auto& a) { return a ? a->sha256 : std::string(); };
        if (sha(asset) == sha(now)) continue;
        changed.push_back(key);
        asset = std::move(now);
    }
    if (!changed.empty()) {
        sprite_findings_.clear();
        drop_lookups();
    }
    return changed;
}

std::vector<author::Asset> AssetsInUse::found() const {
    std::vector<author::Asset> out;
    for (const auto& [key, asset] : resolved_) if (asset) out.push_back(*asset);
    return out;
}

std::vector<TexturePtr> AssetsInUse::textures() const {
    std::vector<TexturePtr> out;
    for (const auto& [key, t] : textures_) if (t) out.push_back(t);
    return out;
}

void AssetsInUse::drop_lookups() {
    revision_++;
    images_.clear();
    textures_.clear();
    typefaces_.clear();
    sheets_in_use_.clear();
}

void AssetsInUse::report(std::vector<ui::Finding>& into, const std::vector<ui::Finding>& found) {
    for (const ui::Finding& f : found) {
        const bool known = std::ranges::any_of(into, [&](const ui::Finding& k) { return k.code == f.code && k.entry == f.entry && k.pointer == f.pointer && k.message == f.message; });
        if (known) continue;
        into.push_back(f);
        const std::string where = f.entry.empty() ? "" : " " + f.entry + (f.pointer.empty() ? "" : "#" + f.pointer);
        if (&into == &resolution_findings_ && f.is_error()) log_error("UI assets: ERROR {}{}: {}", f.code, where, f.message);
        else log_warning("{}: {} {}{}: {}", &into == &resolution_findings_ ? "UI assets" : "Sprites", f.is_error() ? "ERROR" : f.severity == ui::Finding::Severity::kWarning ? "WARNING" : "INFO", f.code, where, f.message);
    }
}

}  // namespace mason::editor::uidoc
