#include "agent/character_desk.hpp"

namespace mason::editor::agent {

std::string joint_named(const CharacterDocument& c, std::string_view reference) {
    constexpr std::string_view role = "role:";
    if (reference.find_first_not_of(" \t\r\n") == std::string_view::npos) throw Refusal("empty joint reference");
    if (reference.starts_with(role)) {
        const std::string name(reference.substr(role.size()));
        const char* const id = cc_char_role_joint(c.definition(), name.c_str());
        if (!id) throw Refusal("role " + name + " is not mapped");
        return id;
    }
    const int j = c.joint_index(reference);
    if (j < 0) throw Refusal("no joint " + std::string(reference));
    return c.joints()[static_cast<std::size_t>(j)].id;
}

void need_character_file(const fs::path& file) {
    if (lower(to_utf8(file.extension())) == CharacterDocument::kExtension) return;
    const std::string bytes = read_file(file).value_or("");
    const Handle<cc_char, cc_char_destroy> c(cc_char_read(reinterpret_cast<const std::uint8_t*>(bytes.data()), static_cast<std::int64_t>(bytes.size()), nullptr));
    throw Refusal(to_utf8(file.filename()) + ": " + (c ? "a character file ends in .omchar" : cc_last_error()));
}

}  // namespace mason::editor::agent
