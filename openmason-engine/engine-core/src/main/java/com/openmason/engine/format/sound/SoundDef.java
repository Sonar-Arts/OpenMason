package com.openmason.engine.format.sound;

import java.util.Objects;

/**
 * One sample for an event. Of several for the same event one is picked at random each time.
 *
 * @param event        what it plays for
 * @param filename     its place in the asset's file, or null when it is a resource
 * @param checksum     SHA-256 of the embedded sample as the file says it, or null
 * @param resourcePath a resource of the game that many assets may share ({@code /sounds/Bell.wav}), or null when it is embedded
 * @param volume       above 0
 * @param pitchMin     the range a pitch is drawn from each time...
 * @param pitchMax     ...if {@code variation} is on; else it plays as it is
 */
public record SoundDef(String event, String filename, String checksum, String resourcePath, float volume, float pitchMin,
                       float pitchMax, boolean variation) {

    public SoundDef {
        Objects.requireNonNull(event, "event");
        if ((filename == null) == (resourcePath == null)) {
            throw new IllegalArgumentException("a sound for '" + event + "' is either embedded or a resource");
        }
    }

    /** Whether the sample lies in the asset's file. */
    public boolean isEmbedded() {
        return filename != null;
    }
}
