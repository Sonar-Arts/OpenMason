// What every tool of UI documents begins with: the document that is meant, what is said about it, and its screen.
#pragma once

#include "agent/args.hpp"
#include "agent/services.hpp"
#include "agent/ui_desk.hpp"
#include "uidoc/op_batch.hpp"

namespace mason::editor::agent {

class UiAccess {
public:
    explicit UiAccess(const Services& s) : main(s.main), files(s.files), desk_(s.uis) {}

    MainThread& main;
    FileWriter& files;

    // The rest on the editor's thread.
    UiDesk& desk() const;
    uidoc::Documents& documents() const { return desk().documents(); }
    // By its id, the name or path of its file, or its title; "" the one in front. Throws Refusal, which lists them.
    uidoc::UiDocumentPtr document(const std::string& ref) const;
    Fields about(uidoc::UiDocument& d) const;  // a row of ui_documents
    // Below the project, else the whole path.
    std::string shown(const fs::path& file) const;
    // Its screen, laid out at the size of its frame. Without one null, or with `require` a Refusal.
    uidoc::Screen* laid_out(uidoc::UiDocument& d, bool require) const;
    // A save would bury what a crash left of it: that is for somebody at the editor to decide.
    void require_savable(uidoc::UiDocument& d) const;

private:
    std::optional<uidoc::Recovery::Slot> left_by_a_crash(const uidoc::UiDocument& d) const;
    UiDesk* desk_;
};

Array texts_value(const std::vector<std::string>& all);
template <typename Strings>
Array texts_value(const Strings& all) { return texts_value(std::vector<std::string>(all.begin(), all.end())); }

// What the designer shows, never the document.
class UiPreview {
public:
    explicit UiPreview(UiAccess ui) : ui_(std::move(ui)) {}
    Reply set(const Value& args) const;
    Reply capture(const Value& args) const;
    Reply input(const Value& args) const;
    Reply console(const Value& args) const;

private:
    UiAccess ui_;
};

class UiFiles {
public:
    explicit UiFiles(UiAccess ui) : ui_(std::move(ui)) {}
    Reply save(const Value& args) const;     // to its file, else where its id belongs
    Reply save_as(const Value& args) const;
    Reply export_document(const Value& args) const;  // or, with "deploy", into the game
    Reply import_sbui(const Value& args) const;

private:
    Reply save(const std::string& doc, const std::optional<std::string>& path, bool prompt, bool overwrite) const;
    Reply deploy(const std::string& doc, bool collect_all, bool overwrite) const;
    bool in_game(const fs::path& file) const;

    UiAccess ui_;
};

}  // namespace mason::editor::agent
