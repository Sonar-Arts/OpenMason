package com.openmason.engine.platform.window;

import com.openmason.engine.input.InputCodes;
import com.openmason.engine.platform.input.GamepadSource;
import com.openmason.engine.platform.input.PointerCapture;
import com.openmason.engine.platform.loop.FrameLoop;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;
import org.lwjgl.opengl.GL11;

import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** That the binding of {@code mpl_*} hands things over right, without a desktop; the rules are ctest {@code platform}'s. */
class WindowBindingTest {

    @AfterEach
    void stop() {
        DisplayBackend.terminate();
    }

    @Test
    void aWindowTellsItsSizeAndRunsFrames() {
        DisplayBackend.initializeHeadless();
        Window window = new Window(new WindowSpec("test", 320, 200).appId("test").gl(3, 3, WindowSpec.GlProfile.CORE));
        List<String> told = new ArrayList<>();
        window.addResizeListener((w, h) -> told.add("pixels " + w + "x" + h));
        window.addWindowSizeListener((w, h) -> told.add("size " + w + "x" + h));
        try {
            window.create();
        } catch (IllegalStateException e) {
            assumeTrue(false, "no OpenGL here: " + e.getMessage());
        }
        assertEquals(List.of("pixels 320x200"), told);
        assertTrue(window.isContextCurrent() && window.monitorRefreshHz() > 0);
        assertEquals(10, window.toUiX(10));
        assertEquals(0, window.keys().get(ValueLayout.JAVA_BYTE, InputCodes.KEY_MENU));
        int[] viewport = new int[4];
        GL11.glGetIntegerv(GL11.GL_VIEWPORT, viewport);
        assertEquals(320, viewport[2]);

        PointerCapture capture = new PointerCapture(window, 0.5f);
        List<Float> looked = new ArrayList<>();
        capture.setCaptured(true);
        for (double x : new double[] {10, 14}) capture.onCursor(x, 2, true, (dx, dy) -> looked.addAll(List.of(dx, dy)));
        assertEquals(List.of(2f, 0f), looked);
        capture.temporaryRelease();
        assertTrue(capture.isCaptured());
        capture.setCaptured(false);
        new GamepadSource().poll((button, down) -> { });

        told.clear();
        window.setWindowSize(400, 300);
        FrameLoop loop = new FrameLoop(window, 0.1f, w -> 0L);
        loop.run(new FrameLoop.Frame() {
            private int frames;

            @Override
            public void beforePoll() {
                told.add("before");
            }

            @Override
            public void update(float dt) {
                assertTrue(dt >= 0 && dt <= 0.1f);
                told.add("update");
            }

            @Override
            public void render() {
                if (++frames == 2) window.requestClose();
            }
        });
        assertEquals("before", told.getFirst());
        assertTrue(told.indexOf("pixels 400x300") > 0 && told.indexOf("pixels 400x300") < told.indexOf("update"), told.toString());
        assertTrue(told.contains("size 400x300"));
        assertEquals(2, told.stream().filter("update"::equals).count());
        assertEquals(400, window.width());

        Clipboard.write("caf\u00e9");
        assertEquals("caf\u00e9", Clipboard.read());
        window.destroy();
        window.destroy();
        assertFalse(window.isOpen());
        assertEquals("", Clipboard.read());
    }

    @Test
    void framesKeepToTheLowestLimit() {
        assertEquals(1_000_000_000L / 60, FrameLoop.budgetNanos(true, 144, 60));
        assertEquals(0, FrameLoop.budgetNanos(false, 144, 0));
    }
}
