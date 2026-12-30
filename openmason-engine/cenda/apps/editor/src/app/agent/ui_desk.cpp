#include "agent/ui_desk.hpp"

#include "app/agent/desks.hpp"
#include "app/agent/texture_pixels.hpp"
#include "app/editor.hpp"
#include "view/ui_surface.hpp"

namespace mason::editor {

namespace {

class Desk final : public agent::UiDesk {
public:
    explicit Desk(Editor& editor) : editor_(editor) {}

    uidoc::Documents& documents() override { return uis().open_documents(); }
    uidoc::Stage& stage(uidoc::UiDocument& d) override { return uis().shared().stage(d); }
    uidoc::DocumentView& view(uidoc::UiDocument& d) override { return uis().shared().view(d); }
    uidoc::HostLook look() override { return uis().shared().game.look ? uis().shared().game.look() : uidoc::HostLook(); }

    bool unsaved(const uidoc::UiDocument& d) override { return uis().unsaved(d); }
    void settle(uidoc::UiDocument& d) override { uis().shared().flush_pending(d); }
    bool complete(uidoc::UiDocument& d) override { return uis().complete(d, "Not saved"); }

    void show() override { uis().reveal(); }
    uidoc::Documents::Opened open(const fs::path& file) override {
        documents().project().game();  // documents with its widgets can be read then
        uidoc::Documents::Opened o = documents().open(file);
        if (o.document) uis().opened(o);
        return o;
    }
    void files_written() override {
        if (uis().on_files) uis().on_files();
    }

    cenda::omformat::RgbaImage picture(uidoc::UiDocument& d, const mason::ui::Metrics& frame) override {
        const int width = static_cast<int>(frame.width), height = static_cast<int>(frame.height);
        UiSurface surface;
        const bool painted = stage(d).paint(width, height, frame.ui_scale, frame.pixel_ratio, 0, true,
                                            [&](int w, int h, const std::function<void(mp_surface&)>& draw) { surface.paint(w, h, draw); });
        if (!painted) throw std::runtime_error("The preview cannot run: " + stage(d).error());
        return pixels_of_texture(surface.texture(), width, height, false);
    }

private:
    UiWorkspace& uis() { return editor_.ui_documents(); }
    Editor& editor_;
};

}  // namespace

std::unique_ptr<agent::UiDesk> ui_desk(Editor& editor) { return std::make_unique<Desk>(editor); }

}  // namespace mason::editor
