// What a character can hold in a preview: the items of the active game, with the grips its plugin's manifest points to
// (contract 1.1, "heldItems" in openmason-engine/docs/plugins.md).
#pragma once

#include "model/character_document.hpp"

namespace mason::editor {

struct HeldItem {
    using Matrix = std::array<float, 16>;  // column by column
    std::string id, label, socket;
    Matrix offset{};  // from the socket to the item's model
    ModelAsset model;
};

class HeldItems {
public:
    HeldItems(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {}

    struct Listed {
        std::string id, label;  // id: "<the contribution's>:<the file's name>"
        std::string path;       // in the game's resources
        std::string group;      // the contribution's title
    };
    // Of the active game: one contribution after the other, each by its labels. Reads each file, once for a game.
    const std::vector<Listed>& list();
    bool any() const;  // the active game has some; reads nothing
    // Null when there is no such item, or it cannot be held: `problem` says why. It is read once.
    std::shared_ptr<const HeldItem> find(const std::string& id, std::string* problem);
    void forget();  // looks at the files again

private:
    const HeldItemSource* source_of(const std::string& id) const;
    HeldItem load(const HeldItemSource& source, const Listed& item) const;

    const Contributions& known_;
    const GameTargets& targets_;
    std::string target_;  // whose items these are
    bool listed_ = false;
    std::vector<Listed> list_;
    struct Read {
        std::shared_ptr<const HeldItem> item;
        std::string problem;
    };
    std::map<std::string, Read> read_;
};

// Where the item is on a character in this pose (a matrix a joint). Nothing when it has no such socket: `problem` says so.
std::optional<HeldItem::Matrix> held_at(const HeldItem& item, const CharacterDocument& character, const float* skin, std::string* problem);

}  // namespace mason::editor
