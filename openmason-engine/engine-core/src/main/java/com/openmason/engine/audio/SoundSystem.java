package com.openmason.engine.audio;

import com.openmason.engine.abi.SoundAbi;
import com.openmason.engine.abi.SoundAbi.msnd_sound;
import com.openmason.engine.format.sound.SoundDef;
import org.joml.Vector3f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.util.List;
import java.util.function.Consumer;
import java.util.function.Supplier;

import static com.openmason.engine.audio.MasonSound.F32;
import static com.openmason.engine.audio.MasonSound.I32;

/**
 * The engine's sound system: binding of {@code msnd_*} ({@code mason/sound.h} has the rules). Sounds by name, the sounds
 * of assets as data, loops, delayed sounds, emitters, music by scene, volumes, the listener.
 *
 * <p>Every method may be called from any thread; music scenes belong to one. Without the native library or an audio
 * device every call does nothing: the reason is logged once and kept in {@link #unavailableReason()}.
 */
public final class SoundSystem {

    private static final Logger logger = LoggerFactory.getLogger(SoundSystem.class);
    private static final Cleaner CLEANER = Cleaner.create();

    public static final int BUS_SFX = SoundAbi.MSND_BUS_SFX;
    public static final int BUS_MUSIC = SoundAbi.MSND_BUS_MUSIC;
    public static final int BUS_AMBIENT = SoundAbi.MSND_BUS_AMBIENT;
    public static final int BUS_UI = SoundAbi.MSND_BUS_UI;

    private static final float DEFAULT_VOLUME = 0.5f;

    private static SoundSystem instance;

    private final int deviceMode;
    private final int sampleRate;
    /** The native system; null without the library. */
    private final MemorySegment ptr;
    private volatile String unavailableReason = "not initialized";

    private SoundSystem(int deviceMode, int sampleRate) {
        this.deviceMode = deviceMode;
        this.sampleRate = sampleRate;
        MemorySegment system = null;
        if (MasonSound.isAvailable()) {
            system = SoundAbi.msnd_create();
            if (system.equals(MemorySegment.NULL)) system = null;
        }
        this.ptr = system;
        if (system != null) CLEANER.register(this, new Destroy(system));
    }

    private record Destroy(MemorySegment system) implements Runnable {
        @Override
        public void run() {
            SoundAbi.msnd_destroy(system);
        }
    }

    @FunctionalInterface
    private interface Call<T> {
        T run(Arena arena);
    }

    private <T> T call(T silent, Call<T> call) {
        if (ptr == null) return silent;
        try (Arena arena = Arena.ofConfined()) {
            return call.run(arena);
        }
    }

    public static synchronized SoundSystem getInstance() {
        if (instance == null) instance = new SoundSystem(MasonSound.DEVICE_DEFAULT, 0);
        return instance;
    }

    /** An open system without a device, mixed by {@link #renderOffline}: for tests. */
    public static SoundSystem offline(int sampleRate) {
        SoundSystem s = new SoundSystem(MasonSound.DEVICE_OFFLINE, sampleRate);
        s.initialize();
        return s;
    }

    /** Opens the audio device. May be called again after {@link #cleanup()}. */
    public synchronized void initialize() {
        if (ptr == null) {
            unavailableReason = MasonSound.unavailableReason(); // logged when the library was looked for
            return;
        }
        if (isAvailable()) return;
        unavailableReason = call(null, arena -> SoundAbi.msnd_open(ptr, deviceMode, sampleRate) == 0
            ? null : MasonSound.lastError());
        if (unavailableReason != null) logger.error("Audio disabled: {}", unavailableReason);
        else logger.info("Audio: {}", summary().lines().findFirst().orElse(""));
    }

    /** True while the mixer runs. */
    public boolean isAvailable() {
        return call(false, arena -> SoundAbi.msnd_is_open(ptr) != 0);
    }

    /** Why audio is silent, or null when it is running. */
    public String unavailableReason() {
        return unavailableReason;
    }

    /** Once per frame: frees what is no longer heard and logs what went wrong. */
    public void update() {
        call(null, arena -> {
            if (SoundAbi.msnd_update(ptr) == 0) return null;
            MemorySegment text = arena.allocate(512);
            while (SoundAbi.msnd_warning(ptr, text, 512) == 1) logger.warn("{}", text.getString(0));
            return null;
        });
    }

    /** Stops the device and frees every sound. */
    public synchronized void cleanup() {
        unavailableReason = "shut down";
        call(null, arena -> {
            SoundAbi.msnd_close(ptr);
            return null;
        });
    }

    /** Device, voices and loaded sounds as text, or why audio is silent. */
    public String summary() {
        return call("Audio is disabled: " + unavailableReason, arena -> {
            int capacity = 1 << 16;
            MemorySegment text = arena.allocate(capacity);
            int length = SoundAbi.msnd_summary(ptr, text, capacity);
            return length < 0 ? "Audio is disabled: " + unavailableReason : text.getString(0);
        });
    }

    // ---- loading ----------------------------------------------------------------------------

    /** Loads (or replaces) a sound from a stream the caller opened in its own module; the stream is closed. */
    public void loadSound(String name, InputStream stream) {
        load(name, MasonSound.SOUND, stream);
    }

    /** Loads a music track, which is decoded while it plays; the stream is closed. */
    public void loadMusic(String name, InputStream stream) {
        load(name, MasonSound.MUSIC, stream);
    }

    private void load(String name, int kind, InputStream stream) {
        byte[] bytes;
        try (InputStream in = stream) {
            if (in == null || !isAvailable()) return;
            bytes = in.readAllBytes();
        } catch (IOException e) {
            logger.error("Failed to read sound '{}': {}", name, e.getMessage());
            return;
        }
        call(null, arena -> {
            int r = SoundAbi.msnd_load(ptr, arena.allocateFrom(name), kind,
                arena.allocateFrom(ValueLayout.JAVA_BYTE, bytes), (long) bytes.length);
            if (r != 0) logger.error("Failed to load sound '{}': {}", name, MasonSound.lastError());
            return null;
        });
    }

    public boolean isSoundLoaded(String name) {
        return isLoaded(name, MasonSound.SOUND);
    }

    public boolean isMusicLoaded(String name) {
        return isLoaded(name, MasonSound.MUSIC);
    }

    private boolean isLoaded(String name, int kind) {
        return name != null
            && call(false, arena -> SoundAbi.msnd_is_loaded(ptr, arena.allocateFrom(name), kind) != 0);
    }

    // ---- playback ---------------------------------------------------------------------------

    /**
     * Plays a sound; returns the voice for {@link #stopVoice}, or 0.
     *
     * @param spatial  at (x, y, z), quieter with distance; else at the listener
     * @param priority higher survives when voices run out
     */
    public long play(String name, int bus, float volume, float pitch, boolean spatial, boolean loop, int priority,
                     float x, float y, float z) {
        int flags = (spatial ? MasonSound.SPATIAL : 0) | (loop ? MasonSound.LOOP : 0);
        return call(0L, arena -> SoundAbi.msnd_play(ptr, arena.allocateFrom(name), bus, flags, priority,
            volume, pitch, x, y, z));
    }

    public void playSound(String name) {
        playSoundWithVolume(name, DEFAULT_VOLUME);
    }

    public void playSoundWithVolume(String name, float volume) {
        play(name, BUS_SFX, volume, 1f, false, false, 0, 0, 0, 0);
    }

    public void playSoundAt3D(String name, float volume, float x, float y, float z) {
        play(name, BUS_SFX, volume, 1f, true, false, 0, x, y, z);
    }

    /** Stops a voice from {@link #play}, fading out (0 = cut). */
    public void stopVoice(long voice, float fadeSeconds) {
        call(0, arena -> SoundAbi.msnd_stop(ptr, voice, fadeSeconds));
    }

    /** A looping ambience at this volume from now on: started when needed, paused at 0. Call it every frame. */
    public void setLoopVolume(String name, float volume) {
        call(0, arena -> SoundAbi.msnd_loop(ptr, arena.allocateFrom(name), volume));
    }

    // ---- the sounds of assets ---------------------------------------------------------------

    /**
     * Plays an event of an asset at the listener. {@code sounds} is asked the first time the asset is heard; null = not
     * ready, asked again next time. Returns whether the asset has such an event.
     */
    public boolean playEvent(String asset, String event, float volume, Supplier<AssetSounds> sounds) {
        return playEvent(asset, event, 0, 0, 0, 0, volume, sounds);
    }

    /** {@link #playEvent} at a position. */
    public boolean playEventAt(String asset, String event, float x, float y, float z, float volume, Supplier<AssetSounds> sounds) {
        return playEvent(asset, event, MasonSound.SPATIAL, x, y, z, volume, sounds);
    }

    private boolean playEvent(String asset, String event, int flags, float x, float y, float z, float volume,
                              Supplier<AssetSounds> sounds) {
        if (event == null) return false;
        return call(false, arena -> {
            MemorySegment assetName = arena.allocateFrom(asset), eventName = arena.allocateFrom(event);
            int played = SoundAbi.msnd_play_event(ptr, assetName, eventName, flags, x, y, z, volume);
            if (played == MasonSound.UNKNOWN) {
                AssetSounds brought = sounds.get();
                if (brought == null) return false;
                define(arena, assetName, brought);
                played = SoundAbi.msnd_play_event(ptr, assetName, eventName, flags, x, y, z, volume);
            }
            return played == 1;
        });
    }

    private static MemorySegment text(Arena arena, String text) {
        return text == null ? MemorySegment.NULL : arena.allocateFrom(text);
    }

    private void define(Arena arena, MemorySegment asset, AssetSounds sounds) {
        List<SoundDef> defs = sounds.data() == null ? List.of() : sounds.data().sounds();
        MemorySegment table = arena.allocate(MasonSound.SOUND_BYTES * Math.max(1, defs.size()), 8);
        for (int i = 0; i < defs.size(); i++) {
            SoundDef def = defs.get(i);
            MemorySegment at = table.asSlice(i * MasonSound.SOUND_BYTES, MasonSound.SOUND_BYTES);
            msnd_sound.set_event(at, text(arena, def.event()));
            msnd_sound.set_file(at, text(arena, def.filename()));
            msnd_sound.set_checksum(at, text(arena, def.checksum()));
            msnd_sound.set_resource(at, text(arena, def.resourcePath()));
            msnd_sound.set_volume(at, def.volume());
            msnd_sound.set_pitch_min(at, def.pitchMin());
            msnd_sound.set_pitch_max(at, def.pitchMax());
            msnd_sound.set_variation(at, def.variation() ? 1 : 0);
        }
        int definition = SoundAbi.msnd_define(ptr, asset, arena.allocateFrom(sounds.owner()), table, defs.size());
        if (definition < 0) {
            logger.warn("Sounds of {}: {}", sounds.owner(), MasonSound.lastError());
            return;
        }
        int next;
        while ((next = SoundAbi.msnd_define_next(ptr, definition)) >= 0) {
            byte[] bytes = sample(sounds, defs.get(next));
            if (bytes == null) continue; // the system warns about it
            try (Arena sample = Arena.ofConfined()) {
                int r = SoundAbi.msnd_define_sample(ptr, definition,
                    sample.allocateFrom(ValueLayout.JAVA_BYTE, bytes), (long) bytes.length);
                if (r != 0) logger.warn("Sound '{}' of {}: {}", defs.get(next).event(), sounds.owner(), MasonSound.lastError());
            }
        }
    }

    private static byte[] sample(AssetSounds sounds, SoundDef def) {
        if (def.isEmbedded()) return sounds.embedded() == null ? null : sounds.embedded().apply(def.filename());
        try (InputStream in = sounds.resources() == null ? null : sounds.resources().open(def.resourcePath())) {
            return in == null ? null : in.readAllBytes();
        } catch (IOException e) {
            logger.warn("Sound '{}' of {}: {}", def.event(), sounds.owner(), e.getMessage());
            return null;
        }
    }

    /** Forgets the assets whose name starts with {@code prefix}: they were reloaded. */
    public void forgetAssets(String prefix) {
        call(0, arena -> SoundAbi.msnd_forget(ptr, arena.allocateFrom(prefix)));
    }

    // ---- later, and again and again ----------------------------------------------------------

    /**
     * Long ambience (thunder) made at {@code emittedAt}, {@code distance} blocks away, heard when its sound has travelled
     * here. Arrivals within {@code mergeSeconds} of each other are heard as one, the louder. Seconds of the host's clock.
     */
    public void playDelayed(double emittedAt, double distance, double mergeSeconds, String name, float volume, float pitch) {
        call(0, arena -> SoundAbi.msnd_delay(ptr, emittedAt, distance, mergeSeconds, arena.allocateFrom(name),
            volume, pitch));
    }

    /** Plays the delayed sounds that have arrived. */
    public void playArrived(double nowSeconds) {
        call(0, arena -> SoundAbi.msnd_delay_due(ptr, nowSeconds));
    }

    public void clearDelayed() {
        call(0, arena -> SoundAbi.msnd_delay_clear(ptr));
    }

    /** Repeats a sound every {@code interval} seconds at a place in the world. */
    public void addEmitter(String name, float x, float y, float z, float interval, float volume) {
        call(0, arena -> SoundAbi.msnd_emitter_add(ptr, arena.allocateFrom(name), x, y, z, interval, volume));
    }

    /** Once per frame while the emitters may sound. The origin is where the mixer's 0 0 0 lies in the world. */
    public void updateEmitters(float seconds, double originX, double originY, double originZ) {
        call(0, arena -> SoundAbi.msnd_emitters_update(ptr, seconds, originX, originY, originZ));
    }

    /** x, y, z of each emitter, one after the other. */
    public float[] emitterPositions() {
        return call(new float[0], arena -> {
            int count = SoundAbi.msnd_emitters(ptr, MemorySegment.NULL, 0);
            MemorySegment at = arena.allocate(F32, Math.max(1, count * 3L));
            count = Math.min(count, SoundAbi.msnd_emitters(ptr, at, count));
            return at.asSlice(0, count * 12L).toArray(F32);
        });
    }

    // ---- music ------------------------------------------------------------------------------

    /** Plays a loaded track once, fading out whatever was playing. */
    public void playMusic(String name) {
        call(0, arena -> SoundAbi.msnd_music_play(ptr, arena.allocateFrom(name)));
    }

    public void stopMusic() {
        call(0, arena -> SoundAbi.msnd_music_stop(ptr));
    }

    /** False once the current track has ended. */
    public boolean isMusicPlaying() {
        return call(false, arena -> SoundAbi.msnd_music_playing(ptr) != 0);
    }

    /** The tracks of a scene, played one after the other and round again. */
    public void setPlaylist(String scene, List<MusicTrack> tracks) {
        call(null, arena -> {
            MemorySegment table = arena.allocate(MasonSound.ADDR, Math.max(1, tracks.size() * 2L));
            for (int i = 0; i < tracks.size(); i++) {
                table.setAtIndex(MasonSound.ADDR, i * 2L, arena.allocateFrom(tracks.get(i).name()));
                table.setAtIndex(MasonSound.ADDR, i * 2L + 1, arena.allocateFrom(tracks.get(i).resourcePath()));
            }
            if (SoundAbi.msnd_music_playlist(ptr, arena.allocateFrom(scene), table, tracks.size()) != 0) {
                logger.warn("Playlist '{}': {}", scene, MasonSound.lastError());
            }
            return null;
        });
    }

    /** Whether scenes have music at all; heard on the next {@link #updateMusic}. */
    public void setMusicEnabled(boolean enabled) {
        call(0, arena -> SoundAbi.msnd_music_enable(ptr, enabled ? 1 : 0));
    }

    public boolean isMusicEnabled() {
        return call(false, arena -> SoundAbi.msnd_music_enabled(ptr) != 0);
    }

    /**
     * Once per frame: the scene's playlist plays; null, or a scene without one, is silence. {@code loader} is given each
     * track the scene still needs and answers with {@link #loadMusic}.
     */
    public void updateMusic(String scene, Consumer<MusicTrack> loader) {
        loadTracks(SoundAbi::msnd_music_update, scene, loader);
    }

    /** Loads the tracks of a scene before it is on. */
    public void preloadMusic(String scene, Consumer<MusicTrack> loader) {
        loadTracks(SoundAbi::msnd_music_preload, scene, loader);
    }

    /** The library's next wanted track: 1, with its name and path, or 0. */
    @FunctionalInterface
    private interface Track {
        int next(MemorySegment system, MemorySegment scene, MemorySegment name, MemorySegment path);
    }

    private void loadTracks(Track wanted, String scene, Consumer<MusicTrack> loader) {
        call(null, arena -> {
            MemorySegment name = arena.allocate(MasonSound.ADDR), path = arena.allocate(MasonSound.ADDR);
            MemorySegment sceneName = scene == null ? MemorySegment.NULL : arena.allocateFrom(scene);
            while (wanted.next(ptr, sceneName, name, path) == 1) {
                loader.accept(new MusicTrack(MasonSound.text(name.get(MasonSound.ADDR, 0)),
                    MasonSound.text(path.get(MasonSound.ADDR, 0))));
            }
            return null;
        });
    }

    /** The scene whose playlist is on, or null. */
    public String musicScene() {
        return call(null, arena -> MasonSound.text(SoundAbi.msnd_music_scene(ptr)));
    }

    // ---- the listener, volumes ---------------------------------------------------------------

    /** Where the listener is and looks; call it every frame. */
    public void setListenerFromCamera(Vector3f position, Vector3f front, Vector3f up) {
        call(0, arena -> SoundAbi.msnd_listener(ptr, arena.allocateFrom(F32, position.x, position.y, position.z,
            front.x, front.y, front.z, up.x, up.y, up.z)));
    }

    /** The player's volume (0..1), heard at once in everything. */
    public void setMasterVolume(float volume) {
        setVolume(MasonSound.MASTER, volume);
    }

    /** Volume of the music (0..1). */
    public void setMusicVolume(float volume) {
        setVolume(MasonSound.MUSIC_VOLUME, volume);
    }

    /** Everything quieter by this factor, music too, e.g. under water; 1 = off. */
    public void setEnvironmentGain(float gain) {
        setVolume(MasonSound.ENVIRONMENT, gain);
    }

    /** Muffles effects and ambience, not music or UI, above this many Hz; 0 = off. */
    public void setEnvironmentLowPass(float cutoffHz) {
        setVolume(MasonSound.LOW_PASS, cutoffHz);
    }

    private void setVolume(int which, float value) {
        call(0, arena -> SoundAbi.msnd_set_volume(ptr, which, value));
    }

    /** Systems from {@link #offline} only: mixes {@code frames} stereo frames. */
    public float[] renderOffline(int frames) {
        return call(new float[frames * 2], arena -> {
            MemorySegment out = arena.allocate(F32, frames * 2L);
            if (SoundAbi.msnd_render(ptr, out, frames) != 0) throw new IllegalStateException(MasonSound.lastError());
            return out.toArray(F32);
        });
    }
}
