// What a game says of its asset containers, read from JSON.
#include "omformat/container.hpp"

#include <algorithm>
#include <span>
#include <stdexcept>

namespace cenda::omformat::container {

namespace {

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

const Value* field(const Value& of, std::string_view key) { return given(of, key); }

std::string text(const Value& of, const std::string& where, const char* key, const std::string& usual = "") {
    const Value* v = field(of, key);
    if (v == nullptr) return usual;
    if (v->string() == nullptr) refuse(where + "/" + key + " must be a string");
    return *v->string();
}

std::string required(const Value& of, const std::string& where, const char* key) {
    std::string out = text(of, where, key);
    if (out.empty()) refuse(where + " needs " + key);
    return out;
}

std::vector<std::string> texts(const Value& of, const std::string& where, const char* key) {
    const Value* v = field(of, key);
    if (v == nullptr) return {};
    if (v->string() != nullptr) return {*v->string()};
    std::vector<std::string> out;
    const auto bad = [&] { refuse(where + "/" + key + " must be a list of strings"); };
    if (v->array() == nullptr) bad();
    for (const Value& e : *v->array()) {
        if (e.string() == nullptr) bad();
        out.push_back(*e.string());
    }
    return out;
}

// A typing mistake shows.
void only(const Value& of, const std::string& where, std::initializer_list<std::string_view> known) {
    for (const Field& f : *of.object()) {
        if (std::ranges::find(known, f.first) == known.end()) refuse(where + " has an unknown field " + f.first);
    }
}

const Value& object(const Value& v, const std::string& where) {
    if (v.object() == nullptr) refuse(where + " must be an object");
    return v;
}

// The fields of a container's manifest, or of an element in a list of it.
Description::Fields fields(const Value& of, const std::string& where, std::span<const std::string_view> words) {
    const Value* v = field(of, "fields");
    if (v == nullptr || v->object() == nullptr || v->object()->empty()) refuse(where + "/fields must be an object with fields");
    for (const auto& [key, e] : *v->object()) {
        const std::string at = where + "/fields/" + key;
        if (key == "extensions") refuse(at + " stays as it is, at the end");
        if (e.object() != nullptr && (e.object()->size() != 1 || e.find("keep") == nullptr)) refuse(at + " may only be {\"keep\": ..}");
        const std::string_view word = word_of(e).word;
        if (!word.empty() && std::ranges::find(words, word) == words.end()) refuse(at + ": nothing is called " + std::string(word));
    }
    return *v->object();
}

Description::Rows rows(const Value& of, const std::string& in, const char* key) {
    const Value* v = field(of, key);
    if (v == nullptr) return {};
    const std::string where = in + "/" + key;
    object(*v, where);
    Description::Rows out;
    out.folder = required(*v, where, "folder");
    if (!out.folder.ends_with('/')) refuse(where + "/folder must end with a slash");
    out.model = text(*v, where, "model");
    out.texture = text(*v, where, "texture");
    out.mesh = text(*v, where, "mesh");
    out.clip = text(*v, where, "clip");
    if (const Value* loop = field(*v, "chooseLoop"); loop != nullptr) {
        if (loop->boolean() == nullptr) refuse(where + "/chooseLoop must be true or false");
        out.choose_loop = *loop->boolean();
    }
    out.fields = fields(*v, where, Description::kRowWords);
    only(*v, where, {"folder", "model", "texture", "mesh", "clip", "chooseLoop", "fields"});
    return out;
}

}  // namespace

bool Description::Rows::own() const { return !key_of(fields, "$file").empty(); }

Word word_of(const Value& field) {
    if (field.string() == nullptr || !field.string()->starts_with('$')) return {};
    const std::string_view text = *field.string();
    return text.ends_with('?') ? Word{text.substr(0, text.size() - 1), true} : Word{text};
}

std::string key_of(const Description::Fields& fields, std::string_view word) {
    for (const auto& [key, v] : fields) {
        if (word_of(v).word == word) return key;
    }
    return "";
}

Description read_description(const Value& json, const std::string& where) {
    object(json, where);
    Description c;
    c.name = required(json, where, "name");
    c.manifest = text(json, where, "manifest", c.manifest);
    c.model = text(json, where, "model");
    c.texture = text(json, where, "texture");
    c.mesh = text(json, where, "mesh");
    c.character = text(json, where, "character");
    c.sounds = text(json, where, "sounds");
    c.fields = fields(json, where, Description::kWords);
    c.states = rows(json, where, "states");
    c.variants = rows(json, where, "variants");
    if (const Value* gather = field(json, "gather"); gather != nullptr) {
        const std::string at = where + "/gather";
        object(*gather, at);
        c.gather_into = text(*gather, at, "into");
        if (c.gather_into.empty()) refuse(at + "/into is missing");
        if (!c.gather_into.starts_with('/')) refuse(at + "/into must be a JSON pointer");
        c.gathered = texts(*gather, at, "fields");
        only(*gather, at, {"into", "fields"});
    }
    const std::vector<std::string> need_model = texts(json, where, "needModel");
    if (const Value* types = field(json, "types"); types != nullptr) {
        for (const auto& [id, title] : *object(*types, where + "/types").object()) {
            if (title.string() == nullptr) refuse(where + "/types must be an object of strings");
            c.types.push_back({id, *title.string(), std::ranges::find(need_model, id) != need_model.end()});
        }
    }
    if (c.model.empty() && c.texture.empty()) refuse(where + "/model or texture is missing");
    return c;
}

}  // namespace cenda::omformat::container
