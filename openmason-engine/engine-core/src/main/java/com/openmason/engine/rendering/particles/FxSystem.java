package com.openmason.engine.rendering.particles;

import com.openmason.engine.abi.ParticlesAbi;
import com.openmason.engine.abi.ParticlesAbi.mfx_document_info;
import com.openmason.engine.abi.ParticlesAbi.mfx_handler;
import com.openmason.engine.abi.ParticlesAbi.mfx_parameter;
import com.openmason.engine.abi.ParticlesAbi.mfx_sound;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.format.sound.SoundDef;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.List;

/**
 * An FX system ("campfire", "explosion") with everything that is in its file: several emitters on a timeline, the inputs a
 * game may set, events, a light, sounds and pictures. Play it with {@link FxWorld#play}.
 *
 * <p>A handle of the native document ({@code mfx_document}), which goes from the file's bytes straight into the particle
 * runtime. Immutable, usable from any thread and freed when nothing refers to it; what was played or compiled from it does not
 * need it any more. Two reads of one file are two systems.
 */
public final class FxSystem {

    final MemorySegment handle;
    /** Whether an effect asks for the GPU. */
    final boolean gpu;

    private final String id, objectId, author;
    private final boolean endless;
    private final List<ParticleEffect> effects;
    private final List<String> emitters;
    private final int[] emitterEffects;
    private final List<FxParameter> parameters;
    private final String[] cues, customEvents, forwards, handlerSounds;
    private final SoundData sounds;

    private FxSystem(MemorySegment made) {
        handle = ParticleApi.owned(made, Arena.ofAuto(), ParticlesAbi::mfx_document_close);
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment info = mfx_document_info.allocate(arena);
            ParticleApi.check(ParticlesAbi.mfx_document_get(handle, info));
            id = NativeApi.text(mfx_document_info.get_id(info));
            objectId = NativeApi.text(mfx_document_info.get_object_id(info));
            author = NativeApi.text(mfx_document_info.get_author(info));
            endless = mfx_document_info.get_endless(info) != 0;
            gpu = mfx_document_info.get_gpu(info) != 0;

            List<ParticleEffect> effects = new ArrayList<>();
            for (int i = 0, n = mfx_document_info.get_effects(info); i < n; i++) {
                effects.add(new ParticleEffect(this, i, NativeApi.text(ParticlesAbi.mfx_document_effect(handle, i))));
            }
            this.effects = List.copyOf(effects);

            List<String> emitters = new ArrayList<>();
            emitterEffects = new int[mfx_document_info.get_emitters(info)];
            MemorySegment effect = arena.allocate(ValueLayout.JAVA_INT);
            for (int i = 0; i < emitterEffects.length; i++) {
                emitters.add(NativeApi.text(ParticlesAbi.mfx_document_emitter(handle, i, effect)));
                emitterEffects[i] = effect.get(ValueLayout.JAVA_INT, 0);
            }
            this.emitters = List.copyOf(emitters);

            List<FxParameter> parameters = new ArrayList<>();
            MemorySegment p = mfx_parameter.allocate(arena);
            for (int i = 0, n = mfx_document_info.get_parameters(info); i < n; i++) {
                ParticleApi.check(ParticlesAbi.mfx_document_parameter(handle, i, p));
                parameters.add(new FxParameter(NativeApi.text(mfx_parameter.get_name(p)), FxParameter.Type.values()[mfx_parameter.get_type(p)],
                        mfx_parameter.get_value(p, 0), mfx_parameter.get_value(p, 1), mfx_parameter.get_value(p, 2), mfx_parameter.get_value(p, 3)));
            }
            this.parameters = List.copyOf(parameters);

            cues = new String[mfx_document_info.get_cues(info)];
            for (int i = 0; i < cues.length; i++) cues[i] = NativeApi.text(ParticlesAbi.mfx_document_cue(handle, i));
            int handlers = mfx_document_info.get_handlers(info);
            customEvents = new String[handlers];
            forwards = new String[handlers];
            handlerSounds = new String[handlers];
            MemorySegment h = mfx_handler.allocate(arena);
            for (int i = 0; i < handlers; i++) {
                ParticleApi.check(ParticlesAbi.mfx_document_handler(handle, i, h));
                customEvents[i] = NativeApi.text(mfx_handler.get_custom(h));
                forwards[i] = NativeApi.text(mfx_handler.get_forward(h));
                handlerSounds[i] = NativeApi.text(mfx_handler.get_sound(h));
            }

            List<SoundDef> sounds = new ArrayList<>();
            MemorySegment s = mfx_sound.allocate(arena);
            for (int i = 0, n = mfx_document_info.get_sounds(info); i < n; i++) {
                ParticleApi.check(ParticlesAbi.mfx_document_sound(handle, i, s));
                sounds.add(new SoundDef(NativeApi.text(mfx_sound.get_event(s)), NativeApi.text(mfx_sound.get_file(s)),
                        NativeApi.text(mfx_sound.get_checksum(s)), NativeApi.text(mfx_sound.get_resource(s)), mfx_sound.get_volume(s),
                        mfx_sound.get_pitch_min(s), mfx_sound.get_pitch_max(s), mfx_sound.get_variation(s) != 0));
            }
            this.sounds = new SoundData(sounds);
        }
    }

    /** Reads an {@code .omfx}, or the JSON text {@link #text} gives. @throws IOException what is wrong with it, and where */
    public static FxSystem read(byte[] file) throws IOException {
        return read(file, null);
    }

    /**
     * Reads a game's own file around an {@code .omfx}, as {@code container} describes it: JSON of its {@code extension}, the
     * {@code namespace} of ids and the {@code manifest}'s fields ({@code omformat/omfx_container.hpp}).
     */
    public static FxSystem read(byte[] file, String container) throws IOException {
        ParticleApi.require();
        try (Arena arena = Arena.ofConfined()) {
            // One byte more, so that an empty file is one that is there.
            MemorySegment bytes = arena.allocate(file.length + 1L);
            MemorySegment.copy(file, 0, bytes, ValueLayout.JAVA_BYTE, 0, file.length);
            return new FxSystem(ParticleApi.opened(ParticlesAbi.mfx_document_open(bytes, file.length, text(arena, container))));
        }
    }

    /** One of the engine's own systems: {@code campfire}, {@code explosion}, {@code firework}. */
    public static FxSystem preset(String name) {
        return preset(name, false);
    }

    /** One of the engine's own effects ({@code smoke}, {@code fire}, {@code sparks}, ...). */
    public static ParticleEffect presetEffect(String name) {
        return preset(name, true).effect(name);
    }

    private static FxSystem preset(String name, boolean alone) {
        ParticleApi.require();
        try (Arena arena = Arena.ofConfined()) {
            return new FxSystem(ParticleApi.made(ParticlesAbi.mfx_document_preset(text(arena, name), alone ? 1 : 0)));
        }
    }

    private static MemorySegment text(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s);
    }

    /**
     * The file again: an {@code .omfx}, or with {@code container} the game's own. Sections and files the engine does not know are
     * in it as they were.
     */
    public byte[] write(String container) {
        try (Arena arena = Arena.ofConfined()) {
            return ParticleApi.take(ParticlesAbi.mfx_document_save(handle, text(arena, container)));
        }
    }

    /** As JSON, which {@link #read} takes: without its pictures, sounds and what the engine does not know. */
    public String text() {
        return ParticleApi.text(ParticleApi.take(ParticlesAbi.mfx_document_text(handle)));
    }

    // ---- what is in it ----

    /** Its own name. */
    public String id() { return id; }

    /** What the game it was made for calls it ({@code stonebreak:campfire}), from its container; "" without one. */
    public String objectId() { return objectId; }

    public String author() { return author; }

    /** True when some emitter runs until the instance is stopped. */
    public boolean endless() { return endless; }

    /** What a game may set, in the order of {@link FxInstance#setParam(int, float)}'s index. */
    public List<FxParameter> parameters() { return parameters; }

    /** The parameter called {@code name}, or null. */
    public FxParameter parameter(String name) {
        int index = parameterIndex(name);
        return index < 0 ? null : parameters.get(index);
    }

    int parameterIndex(String name) {
        for (int p = 0, n = parameters.size(); p < n; p++) {
            if (parameters.get(p).name().equals(name)) return p;
        }
        return -1;
    }

    /** Every effect in it, what sub-emitters spawn before what spawns it. */
    public List<ParticleEffect> effects() { return effects; }

    /** The effect called {@code name}, or null. */
    public ParticleEffect effect(String name) {
        for (ParticleEffect e : effects) {
            if (e.name().equals(name)) return e;
        }
        return null;
    }

    /** What the emitter called {@code name} spawns, or null when there is no such emitter. */
    public ParticleEffect emitterEffect(String name) {
        int emitter = emitters.indexOf(name);
        return emitter < 0 ? null : effects.get(emitterEffects[emitter]);
    }

    /** The definitions of the sounds its cues and events name; what it leaves out is the host's to know. */
    public SoundData sounds() { return sounds; }

    /** The sound file {@code path} that {@link #sounds} names, or null when it is not in the document. */
    public byte[] soundFile(String path) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = mfx_sound.allocate(arena);
            List<SoundDef> all = sounds.sounds();
            for (int i = 0; i < all.size(); i++) {
                if (!path.equals(all.get(i).filename())) continue;
                ParticleApi.check(ParticlesAbi.mfx_document_sound(handle, i, s));
                MemorySegment data = mfx_sound.get_data(s);
                return data.address() == 0 ? null : data.reinterpret(mfx_sound.get_size(s)).toArray(ValueLayout.JAVA_BYTE);
            }
        }
        return null;
    }

    // ---- what the world tells of by number ----

    String cueSound(int cue) { return cues[cue]; }

    String handlerForward(int handler) { return forwards[handler]; }

    String handlerSound(int handler) { return handlerSounds[handler]; }

    /** The first handler of the custom event {@code name}, or -1. */
    int customHandler(String name) {
        for (int h = 0; h < customEvents.length; h++) {
            if (name.equals(customEvents[h])) return h;
        }
        return -1;
    }

    @Override
    public String toString() {
        return "FxSystem[" + (objectId.isEmpty() ? id : objectId) + "]";
    }
}
