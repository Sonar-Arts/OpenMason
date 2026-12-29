#include "uidoc/picture.hpp"

#include "omui.hpp"

namespace mason::editor::uidoc {

cenda::omformat::RgbaImage picture_of(Screen& screen, const ui::Metrics& frame, std::uint32_t backdrop) {
    const RasterSurface surface(static_cast<int>(frame.width), static_cast<int>(frame.height));
    clear(surface.get(), backdrop);
    screen.layout(frame);
    screen.paint(surface.get());
    return surface.image();
}

cenda::omformat::RgbaImage picture_of(ArchivePtr document, ScreenOptions options, const ui::Metrics& frame) {
    Screen screen(std::move(document), std::move(options));
    return picture_of(screen, frame);
}

cenda::omformat::RgbaImage thumbnail_of(std::string_view omui, ScreenOptions options) {
    return picture_of(std::make_shared<const author::Archive>(author::read_omui(omui).archive), std::move(options), {640, 360, 0.5f, 1});
}

}  // namespace mason::editor::uidoc
