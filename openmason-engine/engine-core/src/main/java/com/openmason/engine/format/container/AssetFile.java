package com.openmason.engine.format.container;

import com.openmason.engine.abi.ContainerAbi;
import com.openmason.engine.abi.ContainerAbi.mct_fx;
import com.openmason.engine.abi.ContainerAbi.mct_fx_parameter;
import com.openmason.engine.abi.ContainerAbi.mct_info;
import com.openmason.engine.abi.ContainerAbi.mct_sound;
import com.openmason.engine.abi.ContainerAbi.mct_state;
import com.openmason.engine.abi.ContainerAbi.mct_variant;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.fx.FxData;
import com.openmason.engine.format.fx.FxDef;
import com.openmason.engine.format.fx.FxParamValue;
import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.format.sound.SoundDef;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Consumer;

/**
 * A game's file for an object, a texture or an entity ({@link AssetFormat#read}): what it is about, its states and variants, its
 * sounds and FX, and the game's own data as JSON. A handle of the native file ({@code mct_file}), where everything in it lies; it goes
 * when nothing refers to this object or to one of its parts. It never changes, and any thread may read it.
 */
public final class AssetFile {

    private final Arena arena = Arena.ofAuto();
    private final MemorySegment handle;
    private final String id, name, type, notes, defaultState;
    private final boolean model;
    private final Entry content, mesh, character;
    private final List<State> states;
    private final Map<String, Entry> variants, samples = new LinkedHashMap<>();
    private final SoundData sounds;
    private final FxData fx;

    /** What lies in the file at one place. */
    public static final class Entry {
        private final MemorySegment bytes;

        private Entry(MemorySegment bytes) {
            this.bytes = bytes;
        }

        /** Where it lies; it keeps the file. */
        public MemorySegment segment() {
            return bytes;
        }

        /** A copy. */
        public byte[] bytes() {
            return bytes.toArray(ValueLayout.JAVA_BYTE);
        }
    }

    /**
     * What an object can be in, or an entity can do.
     *
     * @param content   the model or texture it shows. Where states only replace a file's model: that model, or null
     * @param mesh      the model made of its picture, or null
     * @param clip      its {@code .omanim}, or null
     * @param clipLoops whether the file says that the clip repeats, which is the asset's choice and not the clip's
     */
    public record State(String name, Entry content, Entry mesh, Entry clip, boolean clipLoops) {
    }

    AssetFile(MemorySegment open) {
        this(open, ContainerAbi::mct_close);
    }

    /**
     * One that a C++ host of the engine has open ({@code mct_file*}).
     *
     * @param release called when nothing refers to it or to one of its parts any more, on any thread
     */
    public static AssetFile of(MemorySegment file, Runnable release) {
        return new AssetFile(file, closed -> release.run());
    }

    private AssetFile(MemorySegment open, Consumer<MemorySegment> close) {
        handle = open.reinterpret(arena, close);
        try (Arena once = Arena.ofConfined()) {
            MemorySegment info = mct_info.allocate(once);
            check(ContainerAbi.mct_get(handle, info));
            id = NativeApi.text(mct_info.get_id(info));
            name = NativeApi.text(mct_info.get_name(info));
            type = NativeApi.text(mct_info.get_type(info));
            notes = NativeApi.text(mct_info.get_notes(info));
            model = mct_info.get_is_model(info) != 0;
            content = entry(mct_info.get_content(info), mct_info.get_content_size(info));
            mesh = entry(mct_info.get_mesh(info), mct_info.get_mesh_size(info));
            character = entry(mct_info.get_character(info), mct_info.get_character_size(info));
            states = states(once, mct_info.get_states(info));
            int usual = mct_info.get_default_state(info);
            defaultState = usual < 0 ? null : states.get(usual).name();
            variants = variants(once, mct_info.get_variants(info));
            sounds = sounds(once, mct_info.get_sounds(info));
            fx = fx(once, mct_info.get_fx(info));
        }
    }

    private static void check(int result) {
        if (result < 0) throw new IllegalStateException(NativeApi.text(ContainerAbi.mct_last_error()));
    }

    private Entry entry(MemorySegment data, long size) {
        return data.equals(MemorySegment.NULL) ? null : new Entry(data.reinterpret(size, arena, null).asReadOnly());
    }

    private List<State> states(Arena once, int count) {
        List<State> out = new ArrayList<>(count);
        MemorySegment s = mct_state.allocate(once);
        for (int i = 0; i < count; i++) {
            check(ContainerAbi.mct_state_get(handle, i, s));
            out.add(new State(NativeApi.text(mct_state.get_name(s)), entry(mct_state.get_content(s), mct_state.get_content_size(s)),
                    entry(mct_state.get_mesh(s), mct_state.get_mesh_size(s)), entry(mct_state.get_clip(s), mct_state.get_clip_size(s)),
                    mct_state.get_clip_loops(s) != 0));
        }
        return List.copyOf(out);
    }

    private Map<String, Entry> variants(Arena once, int count) {
        Map<String, Entry> out = new LinkedHashMap<>();
        MemorySegment v = mct_variant.allocate(once);
        for (int i = 0; i < count; i++) {
            check(ContainerAbi.mct_variant_get(handle, i, v));
            Entry its = entry(mct_variant.get_model(v), mct_variant.get_model_size(v));
            if (its != null) out.put(NativeApi.text(mct_variant.get_name(v)), its);
        }
        return java.util.Collections.unmodifiableMap(out);
    }

    private SoundData sounds(Arena once, int count) {
        List<SoundDef> out = new ArrayList<>(count);
        MemorySegment s = mct_sound.allocate(once);
        for (int i = 0; i < count; i++) {
            check(ContainerAbi.mct_sound_get(handle, i, s));
            SoundDef def = new SoundDef(NativeApi.text(mct_sound.get_event(s)), NativeApi.text(mct_sound.get_entry(s)),
                    NativeApi.text(mct_sound.get_checksum(s)), NativeApi.text(mct_sound.get_resource(s)), mct_sound.get_volume(s),
                    mct_sound.get_pitch_min(s), mct_sound.get_pitch_max(s), mct_sound.get_variation(s) != 0);
            if (def.isEmbedded()) samples.put(def.filename(), entry(mct_sound.get_sample(s), mct_sound.get_sample_size(s)));
            out.add(def);
        }
        return out.isEmpty() ? null : new SoundData(out);
    }

    private FxData fx(Arena once, int count) {
        List<FxDef> out = new ArrayList<>(count);
        MemorySegment b = mct_fx.allocate(once), p = mct_fx_parameter.allocate(once);
        for (int i = 0; i < count; i++) {
            check(ContainerAbi.mct_fx_get(handle, i, b));
            Map<String, FxParamValue> parameters = new LinkedHashMap<>();
            for (int k = 0, n = mct_fx.get_parameters(b); k < n; k++) {
                check(ContainerAbi.mct_fx_parameter_get(handle, i, k, p));
                List<Float> value = new ArrayList<>(4);
                for (int c = 0; c < mct_fx_parameter.get_components(p); c++) value.add(mct_fx_parameter.get_value(p, c));
                parameters.put(NativeApi.text(mct_fx_parameter.get_name(p)), new FxParamValue(value));
            }
            out.add(new FxDef(NativeApi.text(mct_fx.get_event(b)), NativeApi.text(mct_fx.get_fx(b)), mct_fx.get_offset(b, 0),
                    mct_fx.get_offset(b, 1), mct_fx.get_offset(b, 2), parameters, mct_fx.get_tint(b) != 0));
        }
        return out.isEmpty() ? null : new FxData(out);
    }

    public String id() { return id; }

    public String name() { return name; }

    /** As the file says it; null when its format has no types. */
    public String type() { return type; }

    /** What is wrong with it and does not keep it from being used, a line each; null when nothing is. */
    public String notes() { return notes; }

    /** Whether {@link #content} is an {@code .omo}, else it is an {@code .omt}. */
    public boolean isModel() { return model; }

    /** What it is about. */
    public Entry content() { return content; }

    /** The model made of its picture, or null. */
    public Entry mesh() { return mesh; }

    /** The definition of its character ({@code .omchar}), or null. */
    public Entry character() { return character; }

    /** In the order of the file. */
    public List<State> states() { return states; }

    /** The state called {@code name}, or null. */
    public State state(String name) {
        for (State s : states) {
            if (s.name().equals(name)) return s;
        }
        return null;
    }

    /** The state whose content is the file's; null for a file without states, or whose states only replace the model. */
    public String defaultState() { return defaultState; }

    /** Other looks by name, in the order of the file: each with a model of its own. */
    public Map<String, Entry> variants() { return variants; }

    /** Which sounds play on its events, or null. */
    public SoundData sounds() { return sounds; }

    /** The sample {@link SoundDef#filename} names, or null. */
    public byte[] sample(String entry) {
        Entry sample = samples.get(entry);
        return sample == null ? null : sample.bytes();
    }

    /** Which FX play on its events, or null. */
    public FxData fx() { return fx; }

    /**
     * What its manifest has at a JSON pointer ({@code "/extensions/mygame:data"}; "" is all of it), as JSON; null when that is nothing.
     * Data that older files have elsewhere is where the format gathers it.
     */
    public String json(String pointer) {
        try (Arena once = Arena.ofConfined()) {
            return NativeApi.text(ContainerAbi.mct_json(handle, once.allocateFrom(pointer)));
        }
    }

    @Override
    public String toString() {
        return "AssetFile[" + id + "]";
    }
}
