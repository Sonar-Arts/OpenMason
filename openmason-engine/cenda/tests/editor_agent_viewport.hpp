// The picture of the Model workspace without a window: a camera, a gizmo and marks, and pictures that have a size and nothing on them.
#pragma once

#include "editor_agent_test.hpp"

#include "agent/view_previews.hpp"

namespace agent_test {

class HeadlessView final : public ViewDesk {
public:
    Camera eye;
    bool open = true, held = false, shows = false, follows = true;
    std::array<int, 2> panel{1186, 668};  // as large as it was in the Java editor
    Gizmo tool;
    HeldItems* items = nullptr;
    PreviewPicture last;
    int pictures = 0;

    Camera* camera() override { return open ? &eye : nullptr; }
    std::array<int, 2> size() override { return panel; }
    Gizmo& gizmo() override { return tool; }
    bool shows_gizmo() override { return shows; }
    void show_gizmo(bool on) override { shows = on; }
    bool gizmo_follows_choice() override { return follows; }
    bool busy() override { return held; }
    mdd_buffer* marks() override { return marks_.get(); }
    Image picture() override { return blank(panel[0], panel[1]); }
    HeldItems* held_items() override { return items; }
    Image picture(const PreviewPicture& p) override {
        last = p;
        return blank(p.width, p.height);
    }

private:
    Image blank(int width, int height) {
        ++pictures;
        return {width, height, std::vector<unsigned char>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 255)};
    }
    mason::editor::Handle<mdd_buffer, mdd_buffer_destroy> marks_{mdd_buffer_create()};
};

}  // namespace agent_test
