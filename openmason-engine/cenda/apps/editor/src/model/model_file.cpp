#include "model/model_file.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr std::string_view kOmo = ".omo";

const ModelContainer* container_of(const fs::path& name, const Contributions& known) {
    const FileType* t = known.type_of(name);
    return t ? known.containers.find(t->id) : nullptr;
}

}  // namespace

bool ModelFile::can_open(const fs::path& name, const Contributions& known) {
    return lower(to_utf8(name.extension())) == kOmo || container_of(name, known);
}

ModelFile ModelFile::open(const fs::path& name, std::string bytes, const Contributions& known) {
    ModelFile f;
    f.path_ = name;
    f.title_ = to_utf8(name.stem());
    if (lower(to_utf8(name.extension())) == kOmo) {
        f.bytes_ = std::move(bytes);
        return f;
    }
    const ModelContainer* c = container_of(name, known);
    if (!c) throw std::runtime_error("no plugin reads " + to_utf8(name.extension()) + " files");
    f.type_ = c->id;
    std::string error;
    f.archive_ = open_archive(std::move(bytes), name, &error);
    if (!f.archive_) throw std::runtime_error("not an archive: " + error);
    const auto text = f.archive_->read(c->manifest);
    if (!text) throw std::runtime_error("it has no " + c->manifest);
    auto manifest = parse_json(*text, &error);
    if (!manifest) throw std::runtime_error(c->manifest + ": " + error);
    f.manifest_ = std::move(*manifest);

    const auto entry = [&](const Value& in, const std::string& where) {
        return where.starts_with('/') ? in.at_pointer(where).as_string() : where;
    };
    if (!c->title.empty()) f.title_ = f.manifest_.at_pointer(c->title).as_string(f.title_);
    if (!c->object_id.empty()) f.object_id_ = f.manifest_.at_pointer(c->object_id).as_string();
    const auto files = f.archive_->list("");
    const auto first = [&](const Value& in, const std::vector<std::string>& candidates) -> std::string {
        for (const std::string& where : candidates) {
            if (std::string s = entry(in, where); std::ranges::binary_search(files, s)) return s;
        }
        return {};
    };
    f.model_ = first(f.manifest_, c->model);
    // One that cannot be read is no reason not to show the model.
    f.no_character_ = "the file has no character";
    if (const std::string where = first(f.manifest_, c->character); !where.empty()) {
        const std::string character = f.archive_->read(where).value_or("");
        f.character_.reset(cc_char_read(reinterpret_cast<const std::uint8_t*>(character.data()), static_cast<std::int64_t>(character.size()), nullptr));
        if (!f.character_) f.no_character_ = where + " cannot be read: " + cc_last_error();
    }
    const auto read_list = [&](const ModelContainer::List& l, std::vector<std::string>& names, auto& into) {
        const Array* list = l.list.empty() ? nullptr : f.manifest_.at_pointer(l.list).array();
        for (const Value& e : list ? *list : Array{}) {
            const std::string id = entry(e, l.name);
            if (!id.empty() && into.emplace(id, Entry{first(e, l.model), first(e, l.clip)}).second) names.push_back(id);
        }
    };
    read_list(c->variants, f.variant_names_, f.variants_);
    read_list(c->states, f.state_names_, f.states_);
    return f;
}

bool ModelFile::has_clip(std::string_view state) const {
    const auto it = states_.find(state);
    return it != states_.end() && !it->second.clip.empty();
}

bool ModelFile::has_model(std::string_view state) const {
    const auto it = states_.find(state);
    return it != states_.end() && !it->second.model.empty();
}

ModelAsset ModelFile::model(std::string_view variant, std::string_view state) const {
    if (!archive_) {
        ModelAsset a = load_model(bytes_, Bare::yes);
        if (a.name.empty()) a.name = title_;
        return a;
    }
    std::string entry = model_;
    if (const auto v = variants_.find(variant); v != variants_.end() && !v->second.model.empty()) entry = v->second.model;
    else if (const auto s = states_.find(state); s != states_.end() && !s->second.model.empty()) entry = s->second.model;
    const auto bytes = entry.empty() ? std::nullopt : archive_->read(entry);
    if (!bytes) throw std::runtime_error("it has no model");
    return load_model(*bytes, Bare::no);
}

ModelClip ModelFile::clip(std::string_view state) const {
    const auto it = states_.find(state);
    const auto bytes = it == states_.end() || it->second.clip.empty() ? std::nullopt : archive_->read(it->second.clip);
    if (!bytes) throw std::runtime_error("the state has no clip");
    return load_clip(*bytes, character_.get());
}

std::string ModelFile::left_out(const ModelClip& clip) const {
    if (clip.left_out.empty()) return {};
    std::string roles;
    for (const std::string& r : clip.left_out) roles += (roles.empty() ? "" : ", ") + r;
    return "tracks left out for the roles " + roles + ": " + (character_ ? "the character does not map them" : no_character_);
}

}  // namespace mason::editor
