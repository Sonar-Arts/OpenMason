/**
 * Open Mason engine platform: windows, input devices and the frame loop, bound to {@code libmason_platform} ({@code mason/platform.h}, OpenMason #221).
 * What needs no window (bindings, held keys, the fixed step) is in {@code openmason.engine.core}, so that a server never loads this.
 */
module openmason.engine.platform {

    requires transitive openmason.engine.core;
    requires org.lwjgl.opengl;
    requires org.slf4j;

    exports com.openmason.engine.platform.input;
    exports com.openmason.engine.platform.loop;
    exports com.openmason.engine.platform.window;
}
