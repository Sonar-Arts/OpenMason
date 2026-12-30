#include "asset/objects.hpp"

#include "model/asset_picture.hpp"
#include "omformat/omo.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace mason::editor::asset {

namespace {

constexpr auto kLookAgain = std::chrono::seconds(2);
constexpr std::size_t kRecents = 12;

std::string_view trimmed(std::string_view s) {
    constexpr std::string_view kSpace = " \t\r\n\f\v";
    const std::size_t from = s.find_first_not_of(kSpace);
    return from == std::string_view::npos ? std::string_view() : s.substr(from, s.find_last_not_of(kSpace) - from + 1);
}

const Value& first_of(const Value& in, const std::vector<std::string>& pointers) {
    static const Value none;
    for (const std::string& p : pointers) {
        if (const Value& v = in.at_pointer(p); !v.is_null()) return v;
    }
    return none;
}

// The field of a container's manifest that holds this word ("$texture"); "" = none does.
std::string_view field_of(const AssetContainer& c, std::string_view word) {
    for (const auto& [key, v] : c.fields) {
        const std::string* s = v.string();
        if (s && s->starts_with(word) && (s->size() == word.size() || s->substr(word.size()) == "?")) return key;
    }
    return {};
}

std::string text_at(const Value& manifest, const AssetContainer& c, std::string_view word) {
    const std::string_view key = field_of(c, word);
    return key.empty() ? std::string() : manifest[key].as_string();
}

// "Dictionaries" -> "dictionary"
std::string one_of(std::string_view title) {
    std::string s = lower(title);
    if (s.ends_with("ies")) return s.substr(0, s.size() - 3) + "y";
    if (s.ends_with('s')) s.pop_back();
    return s;
}

std::shared_ptr<PluginSource> archive_of(const std::optional<std::string>& packed, const fs::path& on_disk) {
    std::string error;
    return packed ? open_archive(*packed, on_disk, &error) : open_archive(on_disk, &error);
}

cenda::omformat::RgbaImage first_layer(std::string_view omt) {
    namespace format = cenda::omformat::omo::omt;
    const format::Texture t = format::read(std::as_bytes(std::span(omt)));
    cenda::omformat::RgbaImage out;
    const auto shown = std::ranges::find_if(t.layers, [](const format::Layer& l) { return l.visible && !l.png.empty(); });
    const auto layer = shown == t.layers.end() ? t.layers.begin() : shown;
    if (layer != t.layers.end() && !layer->png.empty()) cenda::omformat::decode_image(layer->png, out);
    return out;
}

}  // namespace

// A file as it was when it was read.
struct ObjectIndex::File {
    fs::file_time_type written{};
    std::uintmax_t size = 0;
    std::optional<Object> object;  // none: it cannot be read
};

void Recents::used(const std::string& ref) {
    if (ref.empty()) return;
    const std::string latest = ref;  // it may be one of them
    std::erase(all_, latest);
    all_.insert(all_.begin(), latest);
    if (all_.size() > kRecents) all_.resize(kRecents);
}

ObjectIndex::ObjectIndex(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {}

const std::vector<ObjectIndex::Object>& ObjectIndex::all() {
    const GameTarget* t = targets_.active();
    if (!ever_ || (t ? t->id : "") != target_ || std::chrono::steady_clock::now() - looked_ >= kLookAgain) look(false);
    return all_;
}

void ObjectIndex::refresh() { look(true); }

void ObjectIndex::look(bool again) {
    const GameTarget* const t = targets_.active();
    const std::string id = t ? t->id : "";
    const fs::path tree = t ? targets_.place(*t).tree : fs::path();
    bool different = !ever_ || id != target_ || tree != tree_;
    if (different) files_.clear();
    target_ = id;
    tree_ = tree;
    ever_ = true;

    std::map<std::string, std::shared_ptr<const File>> now;
    for (const AssetContainer* c : known_.asset_containers.all()) {
        const FileType* const type = known_.file_types.find(c->id);
        if (!t || !type) continue;
        for (const std::string& folder : t->folders_of(c->id)) {
            for (const std::string& path : targets_.list(*t, folder)) {
                if (now.contains(path) || known_.type_of(from_utf8(path)) != type) continue;
                const fs::path on_disk = tree.empty() ? fs::path() : tree / from_utf8(path);
                const auto before = files_.find(path);
                std::shared_ptr<const File> file = before == files_.end() ? nullptr : before->second;
                if (file && !tree.empty()) {
                    std::error_code ec;
                    if (fs::last_write_time(on_disk, ec) != file->written || fs::file_size(on_disk, ec) != file->size) file = nullptr;
                }
                if (!file) {
                    file = read(*t, *c, path, on_disk);
                    different = true;
                }
                now.emplace(path, std::move(file));
            }
        }
    }
    different |= now.size() != files_.size();
    files_ = std::move(now);
    for (auto& [path, json] : jsons_) {
        std::optional<std::string> text = t ? targets_.read(*t, path) : std::nullopt;
        if (text == json.text) continue;
        json.value = text ? parse_json(*text).value_or(Value()) : Value();
        json.text = std::move(text);
        different = true;
    }
    if (different || again) {
        all_.clear();
        for (const auto& [path, file] : files_) {
            if (file->object) all_.push_back(*file->object);
        }
        std::ranges::stable_sort(all_, {}, [](const Object& o) { return lower(o.id); });
    }
    if (different) changed();
    looked_ = std::chrono::steady_clock::now();
}

void ObjectIndex::changed() {
    ++revision_;
    pictures_.clear();
    members_.clear();
}

std::shared_ptr<const ObjectIndex::File> ObjectIndex::read(const GameTarget& t, const AssetContainer& c, const std::string& path, const fs::path& on_disk) const {
    auto file = std::make_shared<File>();
    std::optional<std::string> packed;
    if (on_disk.empty()) {
        packed = targets_.read(t, path);
        if (!packed) return file;
    } else {
        std::error_code ec;
        file->written = fs::last_write_time(on_disk, ec);
        file->size = fs::file_size(on_disk, ec);
    }
    const auto archive = archive_of(packed, on_disk);
    const auto text = archive ? archive->read(c.manifest) : std::nullopt;
    std::optional<Value> manifest = text ? parse_json(*text) : std::nullopt;
    if (!manifest || !manifest->object()) return file;
    Object o;
    o.id = text_at(*manifest, c, "$id");
    o.name = text_at(*manifest, c, "$name");
    o.type = lower(trimmed(text_at(*manifest, c, "$type")));
    if (o.type.empty() && !c.folder_by.empty()) o.type = lower(trimmed(manifest->at_pointer(c.folder_by).as_string()));
    o.file_type = c.id;
    o.path = path;
    o.model = c.texture.empty() || (!c.model.empty() && trimmed(text_at(*manifest, c, "$texture")).empty());
    if (o.id.empty()) return file;
    if (o.type.empty()) {
        // What the folder is for says it then.
        o.type = c.types.empty() ? "other" : "model";
        const std::string folder = path.substr(0, path.rfind('/'));
        for (const auto& [key, name] : t.folders) {
            if (c.types.empty() && key.starts_with(lower(c.id) + ".") && name == folder) o.type = key.substr(c.id.size() + 1);
        }
    }
    o.manifest = std::make_shared<const Value>(std::move(*manifest));
    file->object = std::move(o);
    return file;
}

const ObjectIndex::Object* ObjectIndex::find(std::string_view id) {
    if (id.empty()) return nullptr;
    const Object* other = nullptr;
    for (const Object& o : all()) {
        if (o.id != id) continue;
        if (can_be_picked(o)) return &o;
        if (!other) other = &o;
    }
    return other;
}

bool ObjectIndex::can_be_picked(const Object& o) const {
    const auto sets = known_.numeric_ids.all();
    return sets.empty() || std::ranges::any_of(sets, [&](const NumericIds* n) { return n->file_type == o.file_type; });
}

// --- Sets of objects ---

const ObjectGroups* ObjectIndex::group_of(std::string_view ref) const {
    for (const ObjectGroups* g : known_.object_groups.all()) {
        if (trimmed(ref).starts_with(g->prefix)) return g;
    }
    return nullptr;
}

const ObjectIndex::Members& ObjectIndex::members_of(const ObjectGroups& kind) {
    const std::vector<Object>& objects = all();
    const auto [it, fresh] = members_.try_emplace(kind.id);
    if (!fresh) return it->second;
    for (const Object& o : objects) {
        const Array* const names = first_of(*o.manifest, kind.pointers).array();
        if (!names) continue;
        for (const Value& v : *names) {
            std::string_view name = v.string() ? trimmed(*v.string()) : std::string_view();
            if (name.starts_with(kind.prefix)) name = trimmed(name.substr(kind.prefix.size()));
            if (name.empty()) continue;
            std::vector<std::string>& list = it->second[std::string(name)];
            if (std::ranges::find(list, o.id) == list.end()) list.push_back(o.id);
        }
    }
    return it->second;
}

std::vector<std::string> ObjectIndex::groups(const ObjectGroups& kind) {
    std::vector<std::string> out;
    for (const auto& [name, members] : members_of(kind)) out.push_back(name);
    return out;
}

std::vector<std::string> ObjectIndex::members(const ObjectGroups& kind, std::string_view name) {
    name = trimmed(name);
    if (name.starts_with(kind.prefix)) name = trimmed(name.substr(kind.prefix.size()));
    const Members& all_of = members_of(kind);
    const auto it = all_of.find(name);
    return it == all_of.end() ? std::vector<std::string>{} : it->second;
}

std::string ObjectIndex::describe(std::string_view ref) {
    const ObjectGroups* const kind = group_of(ref);
    if (!kind) return std::string(ref);
    const std::vector<std::string> list = members(*kind, ref);
    if (list.empty()) {
        // The files that could say it: those whose data the sets are in.
        const auto containers = known_.asset_containers.all();
        std::string file = "object";
        if (!containers.empty()) {
            const auto it = std::ranges::find_if(containers, [&](const AssetContainer* c) {
                return !c->gather_into.empty() && std::ranges::any_of(kind->pointers, [&](const std::string& p) { return p.starts_with(c->gather_into); });
            });
            file = (it == containers.end() ? containers.front() : *it)->name;
        }
        return std::string(ref) + " (unknown " + one_of(kind->title) + ": no " + file + " declares it)";
    }
    std::string out = "Any of " + std::string(ref) + " (" + std::to_string(list.size()) + " member" + (list.size() == 1 ? "" : "s") + ")";
    for (const std::string& id : list) out += "\n" + id;
    return out;
}

std::string ObjectIndex::group_name(std::string_view name) {
    name = trimmed(name);
    if (const std::size_t colon = name.find(':'); colon != std::string_view::npos) name.remove_prefix(colon + 1);
    std::string out;
    bool begins = true;
    for (const char ch : name) {
        if (ch == '_' || !trimmed({&ch, 1}).size()) {
            begins = true;
            continue;
        }
        if (begins && !out.empty()) out += ' ';
        out += begins && ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - 'a' + 'A') : ch;
        begins = false;
    }
    return out;
}

// --- Numbers ---

const NumericIds* ObjectIndex::numbers_of(std::string_view file_type, std::string_view type) const {
    const std::string wanted = lower(trimmed(type));
    for (const NumericIds* n : known_.numeric_ids.all()) {
        if (n->file_type == file_type && n->type == wanted) return n;
    }
    return nullptr;
}

std::vector<ObjectIndex::Taken> ObjectIndex::taken(const NumericIds& n) {
    std::vector<Taken> out;
    for (const NumericIds::Reserved& r : n.reserved) out.push_back({r.number, r.object, r.name});
    const GameTarget* const t = targets_.active();
    if (!t) return out;
    all();
    const auto folder = t->folders.find(n.folder);
    for (const auto& [path, file] : files_) {  // by the names of the files, as they count when two have the same number
        if (!file->object || folder == t->folders.end() || path.substr(0, path.rfind('/')) != folder->second) continue;
        const Object& o = *file->object;
        if (o.file_type != n.file_type || (n.textures_only && (o.model || o.type != n.type))) continue;
        const std::int64_t number = first_of(*o.manifest, n.number).as_integer(-1);
        if (number >= 0 && number <= INT32_MAX) out.push_back({static_cast<int>(number), o.id, o.name});
    }
    std::ranges::stable_sort(out, {}, &Taken::number);
    return out;
}

std::optional<ObjectIndex::Taken> ObjectIndex::holder(const NumericIds& n, int number, std::string_view but_for) {
    if (number < 0) return std::nullopt;
    const std::vector<Taken> list = taken(n);
    const auto it = std::ranges::find(list, number, &Taken::number);
    if (it == list.end() || lower(trimmed(it->object)) == lower(trimmed(but_for))) return std::nullopt;
    Taken out = *it;
    out.warning = n.warning;
    return out;
}

int ObjectIndex::next_free(const NumericIds& n) {
    int next = n.first;
    for (const Taken& t : taken(n)) {  // sorted
        if (t.number == next) ++next;
    }
    return next;
}

// --- Pictures and files ---

std::shared_ptr<const cenda::omformat::RgbaImage> ObjectIndex::picture(std::string_view ref) {
    std::string id(ref);
    if (const ObjectGroups* const kind = group_of(ref)) {
        const std::vector<std::string> list = members(*kind, ref);
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        id = list.empty() ? std::string() : list[static_cast<std::size_t>(now) % list.size()];
    }
    const Object* const o = find(id);
    if (!o) return nullptr;
    const auto [it, fresh] = pictures_.try_emplace(id);
    if (fresh) it->second = picture_of(*o);
    return it->second;
}

std::shared_ptr<const cenda::omformat::RgbaImage> ObjectIndex::picture_of(const Object& o) const {
    const AssetContainer* const c = known_.asset_containers.find(o.file_type);
    const GameTarget* const t = targets_.active();
    if (!c || !t) return nullptr;
    try {
        const auto archive = archive_of(tree_.empty() ? targets_.read(*t, o.path) : std::nullopt, tree_.empty() ? fs::path() : tree_ / from_utf8(o.path));
        if (!archive) return nullptr;
        const std::string named = text_at(*o.manifest, *c, o.model ? "$model" : "$texture");
        const auto bytes = archive->read(named.empty() ? (o.model ? c->model : c->texture) : named);
        if (!bytes || bytes->empty()) return nullptr;
        cenda::omformat::RgbaImage image = o.model ? model_picture(*bytes) : first_layer(*bytes);
        if (image.width <= 0 || image.height <= 0) return nullptr;
        return std::make_shared<const cenda::omformat::RgbaImage>(std::move(image));
    } catch (const std::exception&) {
        return nullptr;  // it has a name to be shown instead
    }
}

const Value& ObjectIndex::json(const std::string& path) {
    all();
    const auto [it, fresh] = jsons_.try_emplace(path);
    if (fresh) {
        const GameTarget* const t = targets_.active();
        it->second.text = t ? targets_.read(*t, path) : std::nullopt;
        if (it->second.text) it->second.value = parse_json(*it->second.text).value_or(Value());
    }
    return it->second.value;
}

}  // namespace mason::editor::asset
