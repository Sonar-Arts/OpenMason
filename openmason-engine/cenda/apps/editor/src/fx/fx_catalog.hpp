// The FX that assets of a project can use, for what checks their bindings (#211): the project's .omfx files, those the game already
// has (in the containers its plugin describes), and the engine's own, in that order. The first of a name counts.
#pragma once

#include "fx/names.hpp"
#include "plugin/contributions.hpp"

#include <array>

namespace mason::editor::fx {

class FxCatalog {
public:
    enum class Source { project, plugin, preset };
    // A parameter a binding can give a value: one number, three, or a colour of four.
    struct Param {
        std::string name;
        int components = 1;
        std::array<float, 4> usual{};
    };
    static std::string kind_name(int components);  // "scalar", "vector", "colour"
    struct Entry {
        std::string id;
        Source source = Source::preset;
        std::string origin;  // the file in the project, "<game>: <file>", or "engine preset"
        std::vector<Param> params;
        const Param* param(std::string_view name) const;
    };

    FxCatalog() = default;  // knows nothing
    static FxCatalog presets() { return of({}); }
    static FxCatalog of(std::vector<Entry> entries);  // these, then the engine's own
    // project: its folder, "" = none. Of the games only the active one counts.
    static FxCatalog scan(const fs::path& project, const Contributions& known, const GameTargets& targets);

    const std::vector<Entry>& entries() const { return entries_; }
    // "ns:name" is also whatever is just called "name": games put what they ship into a namespace. Null when it is not known.
    const Entry* find(std::string_view id) const;
    const std::vector<std::string>& problems() const { return problems_; }  // files that could not be read: "path: why"

private:
    void add(Entry e);
    void add_project(const fs::path& folder);
    void add_game(const Contributions& known, const GameTargets& targets);
    void add_presets();
    const Entry* exactly(std::string_view id) const;

    std::vector<Entry> entries_;
    std::vector<std::string> problems_;
};

}  // namespace mason::editor::fx
