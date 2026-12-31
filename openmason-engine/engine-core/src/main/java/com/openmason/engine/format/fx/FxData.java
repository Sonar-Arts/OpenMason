package com.openmason.engine.format.fx;

import java.util.List;

/**
 * Which FX play on the events of an asset. The events are those of its sounds
 * ({@link com.openmason.engine.format.sound.SoundData}) and {@link #EVENT_AMBIENT}, which is a state and not a moment: its FX runs as
 * long as the asset is there.
 */
public record FxData(List<FxDef> fx) {

    /** The block was destroyed. */
    public static final String EVENT_BREAK = "break";
    /** The block is being mined. */
    public static final String EVENT_HIT = "hit";
    /** The block was placed in the world. */
    public static final String EVENT_PLACE = "place";
    /** Somebody walked on the block. */
    public static final String EVENT_STEP = "step";
    /** Runs while the asset is there (the smoke of a campfire). */
    public static final String EVENT_AMBIENT = "ambient";

    public FxData {
        fx = List.copyOf(fx);
    }

    /** Those of {@code event}, in the order of the file. */
    public List<FxDef> defsFor(String event) {
        return fx.stream().filter(def -> def.event().equals(event)).toList();
    }

    public boolean isEmpty() {
        return fx.isEmpty();
    }
}
