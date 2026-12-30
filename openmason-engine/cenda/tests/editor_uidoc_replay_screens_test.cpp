// What only shows on a UI document that is laid out: where drops go, and what tools read of its elements. Recorded from the Java editor
// (*.screens, by UiDocScreensFixtureTest; OpenMason #210). Skipped without the painting library.

#include "editor_uidoc_steps.hpp"
#include "uidoc/drop_targets.hpp"
#include "uidoc/inspector.hpp"
#include "uidoc/screen.hpp"

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::replay;

namespace {

const Typeface& font() {
    static const Typeface face = typeface_from(bytes_of(fixture("game:fonts/Minecraft.ttf")));
    return face;
}

class Screens final : public Steps {
    std::optional<std::string> step(const Words& s) override {
        const std::string& what = s[0];
        if (what == "lay") {
            screen_.emplace(doc_->shared_archive(), ScreenOptions{.look = {.typeface = font()}});
            screen_->layout({real32(s[1]), real32(s[2]), real32(s[3]), real32(s[4])});
            std::string out;
            for (const Element& e : screen_->elements()) {
                const ui::Rect r = e.rect();
                out += (out.empty() ? "" : " | ") + e.key();
                for (const float v : {r.x, r.y, r.width, r.height}) out += " " + ui::java_text(v);
            }
            return out;
        }
        if (what == "drop") return drop(real32(s[1]), real32(s[2]), texts(s[3]));
        if (what == "tree") return read([&] { return inspect_tree(doc_->archive(), &*screen_, on(s[1])); });
        if (what == "element") return read([&] { return inspect_element(doc_->archive(), &*screen_, id(s[1]), on(s[2])); });
        if (what == "sheets") return read([&] { return inspect_sheets(doc_->archive(), &*screen_, id(s[1])); });
        return Steps::step(s);
    }

    std::string drop(float x, float y, const std::vector<std::string>& dragged) {
        const CanvasElements elements{screen_->root().key(),
                                      [this](float at_x, float at_y) {
                                          const Element e = screen_->hit_design(at_x, at_y, [](const Element&) { return true; });
                                          return e ? e.key() : std::string();
                                      },
                                      [this](const std::string& key) -> std::optional<CanvasElement> {
                                          const Element e = screen_->find(key);
                                          if (!e) return std::nullopt;
                                          const Element parent = e.parent();
                                          const ui::ComputedStyle style = e.style();
                                          return CanvasElement{parent ? parent.key() : "", e.rect(), std::string(style.keyword("flex-direction", "column")),
                                                               style.keyword("position", "relative") == "absolute"};
                                      }};
        const std::optional<Drop> d = drop_at(elements, root(), x, y, {dragged.begin(), dragged.end()});
        if (!d) return "nowhere";
        std::string out = d->container + " " + d->place.parent + " " + std::to_string(d->place.index);
        for (const float v : {d->x0, d->y0, d->x1, d->y1}) out += " " + ui::java_text(v);
        return out;
    }

    template <typename Read>
    static std::string read(const Read& it) {
        try {
            const std::string text = author::write_json(in_order(it()));
            return std::to_string(text.size()) + " " + digest(text);
        } catch (const std::invalid_argument& e) {
            return e.what();
        }
    }

    std::optional<Screen> screen_;
};

}  // namespace

int main() {
    if (const std::string why = paint_problem(); !why.empty()) return std::printf("skipped: %s\n", why.c_str()), 0;
    const auto screens = [] { return std::make_unique<Screens>(); };
    if (kSameNumbers) replay_all(".screens", screens);
    else if (kSameText) replay_all("drops.screens", screens);  // the others have the size of text in their digests, to the last bit
    else std::printf("skipped: text has another size here\n");
    return failures == 0 ? 0 : 1;
}
