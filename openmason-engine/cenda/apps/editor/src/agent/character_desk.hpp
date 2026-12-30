// The Character workspace, as tools see it.
#pragma once

#include "agent/document_desk.hpp"
#include "model/character_document.hpp"

namespace mason::editor::agent {

class CharacterDesk : public DocumentDesk {
public:
    // What is in front there, or null. Its history is what undo steps through; it is shown in its reference pose.
    std::shared_ptr<CharacterDocument> character() { return std::static_pointer_cast<CharacterDocument>(front()); }

    // One of these that is not open yet (put): an .omchar, or a new one for a model. Throws std::runtime_error.
    virtual std::shared_ptr<CharacterDocument> make(const fs::path& file) = 0;
};

// A joint by its id, its name or "role:<role>": its id. Throws Refusal.
std::string joint_named(const CharacterDocument& c, std::string_view reference);
// An .omchar that a tool wants as such: Refusal with the reason when it is something else.
void need_character_file(const fs::path& file);

}  // namespace mason::editor::agent
