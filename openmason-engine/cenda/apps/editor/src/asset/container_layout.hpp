// What reading and writing a container share: the words in its description, and what the entries of a state or a variant are called.
#pragma once

#include "asset/container.hpp"

namespace mason::editor::asset {

// A field that is filled in: "$fx?" is {"$fx", true}. word is "" for one that says something itself.
struct Word {
    std::string_view word;
    bool optional = false;
};
inline Word word_of(const Value& field) {
    if (!field.string() || !field.string()->starts_with('$')) return {};
    const std::string_view text = *field.string();
    return text.ends_with('?') ? Word{text.substr(0, text.size() - 1), true} : Word{text};
}

// The name of the field a word fills; "" = there is none.
inline std::string key_of(const AssetContainer::Fields& fields, std::string_view word) {
    for (const auto& [key, v] : fields) {
        if (word_of(v).word == word) return key;
    }
    return "";
}

inline std::string entry_of(const AssetContainer::Rows& rows, const std::string& name, const std::string& entry) { return rows.folder + trimmed(name) + "/" + entry; }

}  // namespace mason::editor::asset
