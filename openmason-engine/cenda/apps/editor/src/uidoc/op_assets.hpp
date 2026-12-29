// The ops on what a document depends on, its graphs and its state machines (op_catalog.hpp). Changes of the table are those of the UI
// Assets panel, so the files they write belong to the batch's step, too, and are put back when a later op fails.
#pragma once

#include "uidoc/op_catalog.hpp"

namespace mason::editor::uidoc {

// {path | id, kind?, embed?, optional?, fallback?, requires?, license?}: a file of the project, or an asset it or the game has. A sheet
// brings its texture along. One of that kind that is listed already is left as it is.
void add_dependency(OpScope& s, const Value& o);
void set_dependency(OpScope& s, const Value& o);
void remove_dependency(OpScope& s, const Value& o);  // not one that is still used, unless "force"
void embed_dependency(OpScope& s, const std::string& id);
void refresh_dependency(OpScope& s, const Value& o);
void extract_dependency(OpScope& s, const Value& o);
void relink_dependency(OpScope& s, const Value& o);
// {id | texture, sprites?, skins?, width?, height?}: each list that is given replaces the sheet's. By "texture" the sheet is made when
// there is none. The size is that of the texture; a region or slice that does not fit refuses the op.
void put_sprite_sheet(OpScope& s, const Value& o);

void put_graph(OpScope& s, const Value& o);
void remove_graph(OpScope& s, const Value& o);
void put_state_machine_op(OpScope& s, const Value& o);

ui::DependencyKind dependency_kind(std::string_view word);  // throws Refused, which lists them

}  // namespace mason::editor::uidoc
