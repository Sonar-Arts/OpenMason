package com.openmason.engine.audio;

import com.openmason.engine.format.sound.SoundData;

import java.io.IOException;
import java.io.InputStream;
import java.util.function.Function;

/**
 * The sounds an asset brings, for {@link SoundSystem#playEvent}.
 *
 * @param owner     names the asset in the log
 * @param data      its {@code sounds[]} section; null = none
 * @param embedded  file name -> bytes of a sample inside the asset; null = none
 * @param resources opens the samples it names by path; null = none can be opened
 */
public record AssetSounds(String owner, SoundData data, Function<String, byte[]> embedded, ResourceOpener resources) {

    /** Opens a sample. Resources usually live in the caller's module (JPMS). */
    @FunctionalInterface
    public interface ResourceOpener {
        /** The resource's bytes as a stream, or null when it does not exist. */
        InputStream open(String path) throws IOException;
    }
}
