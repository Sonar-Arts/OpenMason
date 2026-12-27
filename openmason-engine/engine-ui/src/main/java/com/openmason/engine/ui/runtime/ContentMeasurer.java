package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.UiValue;

import java.util.List;

/**
 * Sizes of text and images. The runtime measures them itself with {@code MasonryContentMeasurer}, which names the
 * fonts and pictures to use; any other measurer answers for itself (tests that want sizes of their own).
 */
@FunctionalInterface
public interface ContentMeasurer {

    /** Modes: 0 undefined, 1 exactly, 2 at most. Writes width and height. */
    void measure(UiElement element, float width, int widthMode, float height, int heightMode, float scale, float[] out);

    default float baseline(UiElement element, float width, float height, float scale) {
        return height;
    }

    ContentMeasurer NONE = (element, width, widthMode, height, heightMode, scale, out) -> { };

    /** False when the runtime does the measuring. */
    default boolean measuresItself() {
        return true;
    }

    /** Before the document is built. */
    default void attach(UiDocumentInstance ui) {
        ui.answer("measure", v -> {
            List<UiValue> a = Wire.items(v);
            float[] out = new float[2];
            measure(ui.element(a.get(0)), Wire.real(a.get(1)), Wire.whole(a.get(2)), Wire.real(a.get(3)),
                Wire.whole(a.get(4)), Wire.real(a.get(5)), out);
            return Wire.array(UiValue.of(out[0]), UiValue.of(out[1]));
        });
        ui.answer("baseline", v -> {
            List<UiValue> a = Wire.items(v);
            return UiValue.of(baseline(ui.element(a.get(0)), Wire.real(a.get(1)), Wire.real(a.get(2)), Wire.real(a.get(3))));
        });
    }

    /** Before every update: what it measures with may have changed. */
    default void refresh(UiDocumentInstance ui) {
    }
}
