package com.openmason.engine.audio;

/** One track of a playlist ({@link SoundSystem#setPlaylist}): its sound name and where the host finds it. */
public record MusicTrack(String name, String resourcePath) {
}
