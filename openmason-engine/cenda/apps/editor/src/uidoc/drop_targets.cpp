#include "uidoc/drop_targets.hpp"

#include "uidoc/widgets.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

const ui::Node* container(const ui::Node& root, const std::string& key) {
    const ui::Node* n = find(root, key);
    return n != nullptr && accepts_children(n->type) ? n : nullptr;
}

}  // namespace

std::optional<Drop> drop_at(const CanvasElements& elements, const ui::Node& root, float x, float y, const Names& dragged) {
    if (elements.root.empty()) return std::nullopt;
    std::string key = elements.hit(x, y);
    while (!key.empty()) {
        const bool own = !is_inner(key) && std::ranges::none_of(path_to(root, key), [&](const std::string& id) { return dragged.contains(id); });
        if (own && container(root, key) != nullptr) break;
        const std::optional<CanvasElement> e = elements.find(key);
        key = e ? e->parent : "";
    }
    if (key.empty()) {
        key = elements.root;
        if (dragged.contains(key)) return std::nullopt;
    }
    const ui::Node* node = container(root, key);
    const std::optional<CanvasElement> box = elements.find(key);
    if (node == nullptr || !box) return std::nullopt;

    // The first child whose middle lies past the pointer, and the one before it. Those with a position of their own do not count.
    const bool row = box->direction.starts_with("row"), reverse = box->direction.ends_with("reverse");
    int index = static_cast<int>(node->children.size());
    std::optional<ui::Rect> before, after;
    for (std::size_t i = 0; i < node->children.size() && !after; i++) {
        const std::optional<CanvasElement> child = elements.find(node->children[i]->id);
        if (!child || child->rect.empty() || child->absolute) continue;
        const ui::Rect& r = child->rect;
        const float middle = row ? r.x + r.width / 2.0f : r.y + r.height / 2.0f, pointer = row ? x : y;
        if (reverse ? pointer > middle : pointer < middle) {
            index = static_cast<int>(i);
            after = r;
        } else {
            before = r;
        }
    }

    // The line is between the two, or beside the only one, or at the start of an empty container; as long as the child is wide.
    const auto start = [row](const ui::Rect& r) { return row ? r.x : r.y; };
    const auto end = [row](const ui::Rect& r) { return row ? r.right() : r.bottom(); };
    const float at = after && before ? (end(*before) + start(*after)) / 2.0f : after ? start(*after) - 2 : before ? end(*before) + 2 : start(box->rect) + 4;
    const ui::Rect& c = box->rect;
    const ui::Rect beside = after ? *after : before ? *before : ui::Rect{c.x + 4, c.y + 4, c.width - 8, c.height - 8};
    Drop out{{node->id, "", index}, key};
    if (row) out.x0 = out.x1 = at, out.y0 = beside.y, out.y1 = beside.bottom();
    else out.x0 = beside.x, out.x1 = beside.right(), out.y0 = out.y1 = at;
    return out;
}

}  // namespace mason::editor::uidoc
