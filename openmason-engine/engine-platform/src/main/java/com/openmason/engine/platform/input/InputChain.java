package com.openmason.engine.platform.input;

import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.function.Consumer;

/** Who hears of a window's input, in the order they were added. */
public final class InputChain {

    /** Receives a window's input; keys and the rest have the numbers of {@link com.openmason.engine.input.InputCodes}. Main thread. */
    public interface Listener {
        /** @param key -1 for one that is not known */
        default void key(int key, int scancode, int action, int mods) {
        }

        default void character(int codePoint) {
        }

        default void mouseButton(int button, int action, int mods) {
        }

        /** In the desktop's units. */
        default void cursor(double x, double y) {
        }

        default void scroll(double xOffset, double yOffset) {
        }

        default void focus(boolean focused) {
        }
    }

    private final List<Listener> listeners = new CopyOnWriteArrayList<>();

    public void add(Listener listener) {
        listeners.add(listener);
    }

    /** For the window, which hands out its events. */
    public void forEach(Consumer<Listener> event) {
        listeners.forEach(event);
    }
}
