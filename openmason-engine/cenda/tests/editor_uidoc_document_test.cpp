// UI documents without their window (apps/editor uidoc/; OpenMason #210): the tree, steps to undo, what is chosen.

#include "omui.hpp"
#include "uidoc/ui_document.hpp"

#include <cstdio>

using namespace mason::editor;
using namespace mason::editor::uidoc;

namespace {

int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

author::Archive screen() {
    author::Archive a;
    a.manifest.document_id = "demo:ui/screen";
    a.document.root = make_node("root", "Box");
    return a;
}

Command add(const std::string& id, std::string merge = "") {
    return {"Add " + id, [id](Edit& e) {
                e.set_root(insert(e.root(), {"root", "", kLast}, make_node(id, "Box")));
                e.selection = {id};
            }, std::move(merge)};
}

void ids_and_names() {
    CHECK(sanitized("ScrollView") == "scroll_view");
    CHECK(sanitized("demo:ui/StoneButton") == "stone_button");
    CHECK(sanitized("9 lives") == "n_9_lives");
    CHECK(sanitized("") == "n_");
    CHECK(fresh_id("Button", {}) == "button");
    CHECK(fresh_id("Button", {"button"}) == "button_2");
    CHECK(fresh_id("button_2", {"button", "button_2"}) == "button_3");
}

void steps() {
    UiDocument d(screen(), UiDocument::Origin::fresh);
    CHECK(d.unsaved());
    d.history().mark_saved();
    CHECK(d.execute(add("a")) && d.execute(add("b")) && d.primary() == "b" && d.unsaved());
    CHECK(ids(d.root()) == (Keys{"root", "a", "b"}));
    CHECK(d.history().undo() && d.primary() == "a" && d.message == "Undo Add b");
    CHECK(d.history().undo() && !d.unsaved() && !d.history().undo());
    CHECK(d.history().redo() && d.steps().redo_labels() == (std::vector<std::string>{"Add b"}));

    // Steps with the same key are one until the drag ends.
    CHECK(d.execute(add("c", "drag")) && d.execute(add("d", "drag")) && d.steps().undo_labels().size() == 2);
    d.end_interaction();
    CHECK(d.execute(add("e", "drag")) && d.steps().undo_labels().size() == 3);

    // One that fails leaves everything as it was, and one that changes nothing is no step.
    const std::uint64_t revision = d.revision();
    CHECK(!d.execute(compound("Both", {add("x"), {"Fail", [](Edit& e) { e.require("nobody"); }}})));
    CHECK(d.message == "No element 'nobody' in the document" && d.revision() == revision);
    CHECK(d.execute({"Choose", [](Edit& e) { e.selection = {"root"}; }}) && d.primary() == "root" && d.steps().undo_labels().size() == 3);

    const UiHistory::Checkpoint before = d.checkpoint();
    CHECK(d.execute(add("f")) && d.execute(add("g")) && d.roll_back(before) && !d.history().can_redo());
    CHECK(find(d.root(), "f") == nullptr && find(d.root(), "e") != nullptr && !d.roll_back(before));
}

void tree() {
    NodePtr root = make_node("root", "Box");
    root = insert(root, {"root", "", kLast}, make_node("a", "Box"));
    root = insert(root, {"a", "", 0}, make_node("b", "Label"));
    root = insert(root, {"root", "", 0}, make_node("c", "Label"));
    CHECK(ids(*root) == (Keys{"root", "c", "a", "b"}) && path_to(*root, "b") == (Keys{"root", "a", "b"}));
    CHECK(locate(*root, "b") == (Place{"a", "", 0}) && !locate(*root, "root") && contains(*root, "a", "b"));
    CHECK(topmost(*root, {"b", "a", "c"}) == (Keys{"c", "a"}));
    const NodePtr next = remove(root, "c");
    CHECK(ids(*next) == (Keys{"root", "a", "b"}) && find(next, "a") == find(root, "a"));  // shared
    CHECK(remove(root, "nobody") == root);
}

}  // namespace

int main() {
    ids_and_names();
    tree();
    steps();
    return failures == 0 ? 0 : 1;
}
