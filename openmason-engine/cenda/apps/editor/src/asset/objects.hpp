// The objects of the active game: every asset container in its folders, by id. For whoever refers to one: pickers, lists of ids, forms. The Java
// editor's AssetCatalog, SBODictionaryIndex and StonebreakNumericIds, by what the plugin describes.
#pragma once

#include "asset/asset_state.hpp"
#include "omformat/image.hpp"

#include <chrono>

namespace mason::editor::asset {

// What was picked last, the latest first, at most twelve. Shared by everything that picks.
class Recents {
public:
    void used(const std::string& ref);
    const std::vector<std::string>& all() const { return all_; }

private:
    std::vector<std::string> all_;
};

class ObjectIndex {
public:
    ObjectIndex(const Contributions& known, const GameTargets& targets);

    struct Object {
        std::string id, name, type;  // type in lower case
        std::string file_type;
        std::string path;            // in the game's resources
        bool model = true;
        std::shared_ptr<const Value> manifest;
    };
    // Sorted by id without regard to case. Looks at the folders again at most every two seconds, and reads what changed.
    const std::vector<Object>& all();
    void refresh();  // at once
    const Object* find(std::string_view id);  // of two with this id, a fish to eat and one that swims, the one that can be picked
    std::uint64_t revision() const { return revision_; }  // another one after a change

    // Sets of objects (ObjectGroups). `ref`: with the prefix or, in members(), without.
    const ObjectGroups* group_of(std::string_view ref) const;  // null: it is an object's id
    std::vector<std::string> groups(const ObjectGroups& kind);  // sorted, without the prefix
    std::vector<std::string> members(const ObjectGroups& kind, std::string_view name);
    std::string describe(std::string_view ref);  // for a tooltip
    static std::string group_name(std::string_view name);  // "ns:wooden_planks" -> "Wooden Planks"

    // Numbers (NumericIds). `type`: an object's.
    struct Taken {
        int number = 0;
        std::string object, name;
        std::string warning = {};  // of holder(): NumericIds::warning
    };
    const NumericIds* numbers_of(std::string_view file_type, std::string_view type) const;  // null: these have none
    std::vector<Taken> taken(const NumericIds& n);  // sorted
    std::optional<Taken> holder(const NumericIds& n, int number, std::string_view but_for);  // another object that has it
    int next_free(const NumericIds& n);

    // What stands for an object: the picture on its model's face 0, or its texture's first visible layer. For a group its members take
    // turns, one a second. None when there is none; asked once.
    std::shared_ptr<const cenda::omformat::RgbaImage> picture(std::string_view ref);

    // A JSON file of the game's resources; null when there is none.
    const Value& json(const std::string& path);

    const Contributions& known() const { return known_; }
    // Whether lists to pick from have objects of this file type: those with numbers, or all where nothing has any.
    bool can_be_picked(const Object& o) const;
    Recents recents;

private:
    struct File;
    struct Json {
        std::optional<std::string> text;
        Value value;
    };
    using Members = std::map<std::string, std::vector<std::string>, std::less<>>;  // by the name of the set

    void look(bool again);
    std::shared_ptr<const File> read(const GameTarget& t, const AssetContainer& c, const std::string& path, const fs::path& on_disk) const;
    const Members& members_of(const ObjectGroups& kind);
    std::shared_ptr<const cenda::omformat::RgbaImage> picture_of(const Object& o) const;
    void changed();

    const Contributions& known_;
    const GameTargets& targets_;
    std::vector<Object> all_;
    std::map<std::string, std::shared_ptr<const File>> files_;  // by path, with what they were like
    std::map<std::string, std::shared_ptr<const cenda::omformat::RgbaImage>, std::less<>> pictures_;
    std::map<std::string, Members> members_;  // by the kind's id
    std::map<std::string, Json> jsons_;
    std::string target_;
    fs::path tree_;
    std::chrono::steady_clock::time_point looked_{};
    bool ever_ = false;
    std::uint64_t revision_ = 0;
};

}  // namespace mason::editor::asset
