// The picture of a UI document in a texture (view/ui_surface.hpp), on the graphics card and on the CPU, and its small one for the browser.

std::vector<unsigned char> pixels_of(const UiSurface& s, int width, int height) {
    unsigned frame = 0;
    glGenFramebuffers(1, &frame);
    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.texture(), 0);
    std::vector<unsigned char> out(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &frame);
    return out;
}

void uidoc_surface() {
    using Path = UiSurface::Path;
    if (!uidoc::paint_problem().empty()) return;
    const std::string omui = read_file(fs::path(UI_DOCUMENTS) / "script/scripted_pause.omui").value();
    const auto document = std::make_shared<const mason::ui::author::Archive>(mason::ui::author::read_omui(omui).archive);
    uidoc::Screen screen(document, {});
    constexpr int kWidth = 500, kHeight = 400;
    const auto draw = [&](mp_surface& to) {
        uidoc::clear(to, uidoc::kBackdrop);
        screen.layout({kWidth, kHeight, 1, 1});
        screen.paint(to);
    };

    // What others have set stays set, samplers too: Skia uses its own.
    unsigned sampler = 0, texture = 0, frame = 0;
    glGenSamplers(1, &sampler);
    glGenTextures(1, &texture);
    glGenFramebuffers(1, &frame);
    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glActiveTexture(GL_TEXTURE1);
    glBindSampler(1, sampler);
    glBindTexture(GL_TEXTURE_2D, texture);
    glViewport(1, 2, 3, 4);
    glEnable(GL_DEPTH_TEST);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 7);
    const auto kept = [&](const char* when) {
        const auto is = [](GLenum what, int value) {
            int now[4]{};
            glGetIntegerv(what, now);
            return now[0] == value;
        };
        const bool all = is(GL_FRAMEBUFFER_BINDING, static_cast<int>(frame)) && is(GL_ACTIVE_TEXTURE, GL_TEXTURE1) && is(GL_SAMPLER_BINDING, static_cast<int>(sampler)) &&
                         is(GL_TEXTURE_BINDING_2D, static_cast<int>(texture)) && is(GL_VIEWPORT, 1) && glIsEnabled(GL_DEPTH_TEST) && is(GL_UNPACK_ROW_LENGTH, 7) && is(GL_CURRENT_PROGRAM, 0);
        if (!all) std::fprintf(stderr, "state changed: %s\n", when);
        return all && glGetError() == GL_NO_ERROR;
    };
    {
        UiSurface gpu, cpu(Path::raster);
        gpu.paint(kWidth, kHeight, draw);
        CHECK(kept("on the graphics card") && gpu.texture() != 0 && gpu.u1() == 500.f / 512 && gpu.v1() == 400.f / 416 && UiSurface::skia_contexts() == 1);
        cpu.paint(kWidth, kHeight, draw);
        CHECK(kept("on the CPU") && cpu.texture() != 0);
        const auto a = pixels_of(gpu, kWidth, kHeight), b = pixels_of(cpu, kWidth, kHeight);
        glBindFramebuffer(GL_FRAMEBUFFER, frame);
        // Edges and glyphs are smoothed by other hands; everything else is the same.
        std::size_t other = 0, painted = 0;
        for (std::size_t i = 0; i < a.size(); i += 4) {
            const auto far = [&](std::size_t c) { return std::abs(a[i + c] - b[i + c]) > 3; };
            other += far(0) || far(1) || far(2);
            painted += a[i] != 0x1B || a[i + 1] != 0x1D;
        }
        std::printf("%zu of %zu painted pixels differ between the graphics card and the CPU\n", other, painted);
        CHECK(painted > 360 * 260 * 9 / 10 && other < painted / 50);
        CHECK(a[0] == 0x1B && a[1] == 0x1D && a[2] == 0x21 && a[3] == 0xFF);

        // One Skia for all; another size and another way keep nothing of the old picture.
        UiSurface second;
        second.paint(20, 20, [](mp_surface& to) { uidoc::clear(to, 0xFF102030); });
        CHECK(UiSurface::skia_contexts() == 1 && pixels_of(second, 1, 1)[2] == 0x30);
        glBindFramebuffer(GL_FRAMEBUFFER, frame);
        second.paint(90, 50, [](mp_surface& to) { uidoc::clear(to, 0xFF405060); });
        CHECK(pixels_of(second, 90, 50).back() == 0xFF && pixels_of(second, 90, 50)[2] == 0x60);
        glBindFramebuffer(GL_FRAMEBUFFER, frame);
        second.set_path(Path::raster);
        CHECK(second.texture() == 0);
        try {
            gpu.paint(kWidth, kHeight, [](mp_surface&) { throw std::runtime_error("stop"); });
            CHECK(false);
        } catch (const std::runtime_error&) {
        }
        CHECK(kept("after a failure"));
    }
    CHECK(UiSurface::skia_contexts() == 0 && kept("when all is gone"));
    glBindSampler(1, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glDisable(GL_DEPTH_TEST);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteSamplers(1, &sampler);
    glDeleteTextures(1, &texture);
    glDeleteFramebuffers(1, &frame);

    const Contributions known;
    Registry<GameTarget> none{"game target"};
    const GameTargets targets(none);
    const auto game = std::make_shared<const uidoc::GameUi>(known, targets);
    const auto small = uiwork::ui_thumbnails(game)(fs::path(UI_DOCUMENTS) / "script/scripted_pause.omui", omui);
    const auto* image = std::get_if<cenda::omformat::RgbaImage>(&small);
    CHECK(image && image->width == 640 && image->height == 360 && image->pixels[0] == 0x1B);
}
