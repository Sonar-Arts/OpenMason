package com.openmason.engine.platform.window;

import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.abi.PlatformAbi;
import com.openmason.engine.platform.abi.PlatformAbi.mpl_window_desc;
import com.openmason.engine.util.EngineProperties;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.platform.MasonPlatform.ADDR;
import static com.openmason.engine.platform.MasonPlatform.I32;

/** What a host asks of its window: {@code mpl_window_desc} ({@code mason/platform.h}). GL 3.3 core and centred unless it says otherwise. */
public final class WindowSpec {

    /** The GL profile to request. */
    public enum GlProfile { CORE, COMPAT }

    private static final int COMPATIBILITY = 1, FORWARD = 2, DEBUG = 4, HIDDEN = 8, CENTERED = 32;
    private static final long BYTES = 72;

    private final String title;
    private final int width;
    private final int height;
    private int glMajor = 3;
    private int glMinor = 3;
    private int flags = CENTERED | (EngineProperties.flag("gldebug") ? DEBUG : 0);
    private String appId;
    private int swapInterval;

    /** @param width in the desktop's units, as {@code height} */
    public WindowSpec(String title, int width, int height) {
        this.title = title;
        this.width = width;
        this.height = height;
    }

    public WindowSpec gl(int major, int minor, GlProfile profile) {
        glMajor = major;
        glMinor = minor;
        flags = profile == GlProfile.COMPAT ? flags | COMPATIBILITY : flags & ~COMPATIBILITY;
        return this;
    }

    /** macOS wants this for a core profile. */
    public WindowSpec forwardCompatible() {
        flags |= FORWARD;
        return this;
    }

    /** What desktops on Linux know the program by. */
    public WindowSpec appId(String id) {
        appId = id;
        return this;
    }

    /** Never shown: for drawing into textures. */
    public WindowSpec hidden() {
        flags |= HIDDEN;
        return this;
    }

    /** 0 = never wait for the display. */
    public WindowSpec swapInterval(int interval) {
        swapInterval = interval;
        return this;
    }

    MemorySegment create() {
        MasonPlatform.API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment d = arena.allocate(BYTES, 8);
            mpl_window_desc.set_title(d, arena.allocateFrom(title));
            mpl_window_desc.set_app_id(d, appId == null ? MemorySegment.NULL : arena.allocateFrom(appId));
            mpl_window_desc.set_width(d, width);
            mpl_window_desc.set_height(d, height);
            mpl_window_desc.set_gl_major(d, glMajor);
            mpl_window_desc.set_gl_minor(d, glMinor);
            mpl_window_desc.set_flags(d, flags);
            mpl_window_desc.set_swap_interval(d, swapInterval);
            return PlatformAbi.mpl_window_create(d);
        }
    }
}
