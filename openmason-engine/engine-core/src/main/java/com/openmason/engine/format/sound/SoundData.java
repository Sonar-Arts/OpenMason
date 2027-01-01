package com.openmason.engine.format.sound;

import java.util.List;

/**
 * Which sounds play on the events of an asset. Events are free names: a block has {@link #EVENT_BREAK}, {@link #EVENT_HIT},
 * {@link #EVENT_PLACE} and {@link #EVENT_STEP}, an entity may have "hurt", a door "open".
 */
public record SoundData(List<SoundDef> sounds) {

    /** The block was destroyed. */
    public static final String EVENT_BREAK = "break";
    /** The block is being mined. */
    public static final String EVENT_HIT = "hit";
    /** The block was placed in the world. */
    public static final String EVENT_PLACE = "place";
    /** Somebody walked on the block. */
    public static final String EVENT_STEP = "step";

    public SoundData {
        sounds = List.copyOf(sounds);
    }

    /** Those of {@code event}, in the order of the file. */
    public List<SoundDef> defsFor(String event) {
        return sounds.stream().filter(def -> def.event().equals(event)).toList();
    }

    public boolean isEmpty() {
        return sounds.isEmpty();
    }
}
