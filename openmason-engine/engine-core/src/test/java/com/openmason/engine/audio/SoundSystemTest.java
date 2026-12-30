package com.openmason.engine.audio;

import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.format.sound.SoundDef;
import org.joml.Vector3f;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import java.io.ByteArrayInputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The {@code msnd_*} binding: handshake, and that every argument arrives where it should. The rules are ctest {@code sound}. */
@Tag("integration")
class SoundSystemTest {

    private static final int RATE = 48000;
    private static final float CENTRE = 0.70710678f;
    private static final float EPS = 2e-3f;

    private SoundSystem sound;

    @BeforeEach
    void open() {
        assumeTrue(MasonSound.isAvailable(), MasonSound::unavailableReason);
        sound = SoundSystem.offline(RATE);
        assertTrue(sound.isAvailable());
        assertNull(sound.unavailableReason());
    }

    @AfterEach
    void close() {
        if (sound != null) sound.cleanup();
    }

    /** A WAV of {@code frames} frames of 0.5. */
    private static byte[] half(int frames, int channels) {
        int data = frames * channels * 2;
        ByteBuffer b = ByteBuffer.allocate(44 + data).order(ByteOrder.LITTLE_ENDIAN);
        b.put("RIFF".getBytes()).putInt(36 + data).put("WAVEfmt ".getBytes()).putInt(16).putShort((short) 1)
            .putShort((short) channels).putInt(RATE).putInt(RATE * channels * 2).putShort((short) (channels * 2))
            .putShort((short) 16).put("data".getBytes()).putInt(data);
        while (b.hasRemaining()) b.putShort((short) 16384);
        return b.array();
    }

    private void load(String name) {
        sound.loadSound(name, new ByteArrayInputStream(half(RATE, 1)));
        assertTrue(sound.isSoundLoaded(name));
    }

    private float[] last(int frames) {
        float[] out = sound.renderOffline(frames);
        return new float[] {out[out.length - 2], out[out.length - 1]};
    }

    @Test
    void playsAtTheListenerAndInTheWorld() {
        load("blip");
        long voice = sound.play("blip", SoundSystem.BUS_UI, 0.8f, 1f, false, false, 0, 0, 0, 0);
        assertEquals(0.4f * CENTRE, last(512)[0], EPS);
        sound.stopVoice(voice, 0f);
        assertEquals(0f, last(512)[0], EPS);

        sound.setListenerFromCamera(new Vector3f(100, 0, 0), new Vector3f(0, 0, -1), new Vector3f(0, 1, 0));
        sound.playSoundAt3D("blip", 1f, 110f, 0f, 0f); // 10 to the right
        assertArrayEquals(new float[] {0f, 0.05f}, last(512), EPS);
    }

    @Test
    void volumesReachTheirBus() {
        load("hum");
        sound.setMasterVolume(0.5f);
        sound.setEnvironmentGain(0.5f);
        sound.setEnvironmentLowPass(1000f);
        sound.setMusicVolume(0f);
        sound.setLoopVolume("hum", 1f);
        assertEquals(0.125f * CENTRE, last(RATE / 10)[0], EPS);
    }

    @Test
    void anAssetIsBroughtOnceAndItsSampleShared() {
        List<String> opened = new ArrayList<>();
        SoundData data = new SoundData(List.of(
            new SoundDef("step", null, null, "/step.wav", 0.5f, 0.9f, 1.1f, false),
            new SoundDef("break", "sounds/b.wav", "feed", null, 1f, 1f, 1f, true),
            new SoundDef("hit", null, null, "/missing.wav", 1f, 1f, 1f, false)));
        AssetSounds[] ready = {null};
        assertFalse(sound.playEvent("block/a", "step", 1f, () -> ready[0]), "not ready yet");
        ready[0] = new AssetSounds("x:a", data, f -> {
            opened.add(f);
            return half(RATE, 1);
        }, path -> {
            opened.add(path);
            return path.equals("/step.wav") ? new ByteArrayInputStream(half(RATE, 1)) : null;
        });
        assertTrue(sound.playEvent("block/a", "step", 0.5f, () -> ready[0]));
        assertEquals(0.125f * CENTRE, last(512)[0], EPS);
        assertEquals(List.of("/step.wav", "sounds/b.wav", "/missing.wav"), opened);
        assertTrue(sound.playEventAt("block/a", "break", 0, 0, 0, 1f, () -> null));
        assertFalse(sound.playEvent("block/a", "hit", 1f, () -> null), "a sample that did not come is left out");
        assertTrue(sound.isSoundLoaded("res:/step.wav") && sound.isSoundLoaded("snd:feed"));
        sound.forgetAssets("block/");
        assertFalse(sound.playEvent("block/a", "step", 1f, () -> null));
        sound.update();
    }

    @Test
    void musicOfAScene() {
        sound.setPlaylist("menu", List.of(new MusicTrack("m1", "/m1"), new MusicTrack("m2", "/m2")));
        List<MusicTrack> loaded = new ArrayList<>();
        java.util.function.Consumer<MusicTrack> loader = t -> {
            loaded.add(t);
            sound.loadMusic(t.name(), new ByteArrayInputStream(half(2400, 2)));
        };
        sound.updateMusic("menu", loader);
        assertNull(sound.musicScene(), "off until switched on");
        sound.setMusicEnabled(true);
        assertTrue(sound.isMusicEnabled());
        sound.preloadMusic("menu", loader);
        assertEquals(List.of(new MusicTrack("m1", "/m1"), new MusicTrack("m2", "/m2")), loaded);
        sound.updateMusic("menu", loader);
        assertEquals("menu", sound.musicScene());
        assertTrue(sound.isMusicPlaying() && sound.isMusicLoaded("m1"));
        sound.stopMusic();
        sound.renderOffline(RATE / 4);
        assertFalse(sound.isMusicPlaying());
        sound.playMusic("m2");
        assertTrue(sound.isMusicPlaying());
        sound.updateMusic(null, loader);
        assertEquals(2, loaded.size());
    }

    @Test
    void delayedAndRepeatedSounds() {
        load("boom");
        sound.playDelayed(10, 343, 0.4, "boom", 1f, 1f); // a second away
        sound.playArrived(10.9);
        assertEquals(0f, last(256)[0], EPS);
        sound.playArrived(11);
        assertEquals(0.5f * CENTRE, last(256)[0], EPS);
        sound.playDelayed(11, 0, 0.4, "boom", 1f, 1f);
        sound.clearDelayed();
        sound.playArrived(99);
        assertEquals(0.5f * CENTRE, last(256)[0], EPS);

        sound.addEmitter("boom", 1024, 2, 3, 0.5f, 1f);
        assertArrayEquals(new float[] {1024, 2, 3}, sound.emitterPositions());
        sound.updateEmitters(1f, 1024, 2, 3);
        assertTrue(last(256)[0] > 0.6f * CENTRE);
    }

    @Test
    void footsteps() {
        StrideFootsteps steps = new StrideFootsteps(StrideFootsteps.strideFor(0.9f));
        int fell = 0;
        for (int i = 0; i <= 100; i++) if (steps.update(i * 0.1f, 5f, true, false)) fell++;
        assertEquals(10f / 0.9f, fell, 1.5f);
        assertFalse(steps.update(10.9f, 5f, true, true), "swimming");
        steps.reset();
        assertFalse(steps.update(50f, 5f, true, false), "a new start");
        assertEquals(0.4f, StrideFootsteps.volumeFor(5f));
    }

    @Test
    void afterCleanupEverythingIsSilent() {
        load("x");
        sound.cleanup();
        sound.playSound("x");
        sound.loadSound("y", new ByteArrayInputStream(half(16, 1)));
        assertFalse(sound.isAvailable());
        assertFalse(sound.isSoundLoaded("x") || sound.isSoundLoaded("y"));
        assertEquals("Audio is disabled: shut down", sound.summary());
        sound.initialize();
        assertTrue(sound.summary().startsWith("48000 Hz 'offline'"));
    }
}
