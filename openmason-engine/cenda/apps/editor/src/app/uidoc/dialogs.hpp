// What the workspace asks: a new document, an export with what the game says about it, work left by a crash. What becomes of unsaved work when
// something closes is asked by the editor's SaveFlow. Java: UiEditorDialogs.
#pragma once

#include "app/file_dialog.hpp"
#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

class Dialogs {
public:
    Dialogs(Shared& shared, FileDialog& files) : s_(shared), files_(files) {}
    void create(std::optional<Template> of = {});  // none: the one that was chosen last
    void ask_export(const UiDocumentPtr& d);
    void offer_recovered(std::vector<Recovery::Slot> slots);
    void draw();
    const std::optional<Documents::Exported>& exported() const { return result_; }  // by the export dialog, since it was asked for
    const std::string& deploy_message() const { return deploy_message_; }
    std::function<void(const Documents::Opened&)> opened = [](const Documents::Opened&) {};  // a document came of it

private:
    void draw_new();
    void card(const TemplateInfo& t, float w);
    std::string suggested_id() const;
    void draw_export();
    void draw_exported() const;
    void draw_deploy();
    void plan();
    void deploy(bool overwrite);  // what was planned
    void draw_recovered();

    Shared& s_;
    FileDialog& files_;
    const char* asks_ = nullptr;  // the popup to open with the next frame

    const TemplateInfo* template_ = &kTemplates[0];
    std::string name_, id_;
    bool id_edited_ = false;

    UiDocumentPtr exported_;
    std::string path_;
    bool collect_all_ = false;
    std::optional<Documents::Exported> result_;
    std::optional<Deploy> planned_;  // it would replace files of the game: somebody has to agree first
    std::string deploy_message_;
    bool deploy_failed_ = false;

    std::vector<Recovery::Slot> slots_;
};

}  // namespace mason::editor::uiwork
