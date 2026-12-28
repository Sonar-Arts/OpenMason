// The histories the engine keeps itself, as the History of a document.
#pragma once

#include "core/history.hpp"

#include "cenda/anim_author.h"
#include "cenda/anim_graph_edit.h"
#include "cenda/character_edit.h"

namespace mason::editor {

// The three have the same functions (cenda/character_edit.h describes them).
template <typename T, auto CanUndo, auto CanRedo, auto Undo, auto Redo, auto Label, auto Dirty, auto MarkSaved>
class NativeHistory final : public History {
public:
    explicit NativeHistory(T* session) : session_(session) {}  // borrowed

    bool can_undo() const override { return CanUndo(session_) > 0; }
    bool can_redo() const override { return CanRedo(session_) > 0; }
    bool undo() override { return Undo(session_) >= 0; }
    bool redo() override { return Redo(session_) >= 0; }
    std::string undo_label() const override { return Label(session_, 0); }
    std::string redo_label() const override { return Label(session_, 1); }
    bool dirty() const override { return Dirty(session_) > 0; }
    void mark_saved() override { MarkSaved(session_); }

private:
    T* session_;
};

using CharacterHistory = NativeHistory<cc_charedit, cc_charedit_can_undo, cc_charedit_can_redo, cc_charedit_undo, cc_charedit_redo,
                                       cc_charedit_label, cc_charedit_dirty, cc_charedit_mark_saved>;
using AnimationHistory = NativeHistory<cm_author, cm_author_can_undo, cm_author_can_redo, cm_author_undo, cm_author_redo,
                                       cm_author_label, cm_author_dirty, cm_author_mark_saved>;
using GraphHistory = NativeHistory<cg_doc, cg_doc_can_undo, cg_doc_can_redo, cg_doc_undo, cg_doc_redo, cg_doc_label, cg_doc_dirty,
                                   cg_doc_mark_saved>;

}  // namespace mason::editor
