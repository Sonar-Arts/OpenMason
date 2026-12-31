package com.openmason.engine.anim;

import com.openmason.engine.abi.AnimClipAbi;
import com.openmason.engine.abi.AnimClipAbi.cm_curve_key;
import com.openmason.engine.abi.AnimClipAbi.cm_header;
import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.abi.RigAbi.cr_key;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.format.oma.AnimLayerMeta;
import org.joml.Vector3f;
import org.joml.Vector3fc;

import java.io.IOException;
import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Cleaner;
import java.lang.ref.Reference;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.Set;

/**
 * An {@code .omanim} animation clip as it was authored: a handle on the native document ({@code cm_*}, {@code cenda/anim_clip.h},
 * which has the format and the rules). {@code RigClip} plays it, an animation graph binds it. A clip can also be made in code with
 * the setters.
 *
 * <p>One thread at a time changes it; as many as like may read it. Freed by {@link #close()} or, as a backstop, when unreachable.
 */
public final class AnimClipDocument implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;

    /** Header fields; {@code hasLayer} false = a 1.0 clip without a layer block. */
    public record Header(float fps, float duration, boolean loop, boolean hasLayer, float fadeInSeconds,
                         float fadeOutSeconds, int priority) {
    }

    /** One pose of a track, absolute in the joint's parent frame; {@code easing} ({@code CR_EASE_*}) leads into the next. */
    public record Key(float time, Vector3fc position, Vector3fc rotationDeg, Vector3fc scale, int easing) {
        /** A key the next one is reached from at a constant pace. */
        public Key(float time, Vector3fc position, Vector3fc rotationDeg, Vector3fc scale) {
            this(time, position, rotationDeg, scale, RigAbi.CR_EASE_LINEAR);
        }
    }

    /** One track; {@code role} null = joint-addressed (then {@code partId} is the joint id). */
    public record Track(String partId, String partName, String role, boolean bone, List<Key> keys) {
        public Track {
            keys = List.copyOf(keys);
        }

        /** A track keyed by a profile role (plays on any character of that profile). */
        public static Track forRole(String role, boolean bone, List<Key> keys) {
            return new Track(null, null, role, bone, keys);
        }
    }

    /** A named event; {@code durationSeconds > 0} = a range (BEGIN and END); payload = a JSON object or null. */
    public record Notify(String name, float time, float durationSeconds, String payloadJson) {
    }

    public enum Interp { LINEAR, STEP, CUBIC }

    /** One curve key; tangents (value per second) are used by CUBIC segments. */
    public record CurveKey(float time, float value, float inTangent, float outTangent, Interp interp) {
        public static CurveKey linear(float time, float value) {
            return new CurveKey(time, value, 0f, 0f, Interp.LINEAR);
        }
    }

    public record Curve(String name, List<CurveKey> keys) {
        public Curve {
            keys = List.copyOf(keys);
        }
    }

    public record SyncMarker(String name, float time) {
    }

    public enum RootAxis { X, Y, Z, YAW }

    /** The root-motion track (a part id or {@code role:<role>}) and the axes extracted from it. */
    public record RootMotion(String joint, Set<RootAxis> axes) {
    }

    /** {@link #bindRoles}: the bound copy and how many role tracks had no joint on the character. */
    public record Bound(AnimClipDocument clip, int droppedTracks) {
    }

    private static final class State implements Runnable {
        volatile MemorySegment handle;

        State(MemorySegment handle) {
            this.handle = handle;
        }

        @Override
        public void run() {
            MemorySegment h = handle;
            handle = null;
            if (h != null) AnimClipAbi.cm_clip_destroy(h);
        }
    }

    private final State state;
    private final Cleaner.Cleanable cleanable;

    private AnimClipDocument(MemorySegment handle) {
        this.state = new State(handle);
        this.cleanable = CLEANER.register(this, state);
    }

    // --- Lifetime --------------------------------------------------------------------------------

    /** Takes over a native {@code cm_clip} another binding produced (a retargeted bake). */
    public static AnimClipDocument adopt(MemorySegment handle) {
        if (handle.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        return new AnimClipDocument(handle);
    }

    public static AnimClipDocument create() {
        AnimClipAbi.API.require();
        return adopt(AnimClipAbi.cm_clip_create());
    }

    /** Parses an {@code .omanim} archive. */
    public static AnimClipDocument read(byte[] bytes) throws IOException {
        AnimClipAbi.API.require();
        if (bytes.length == 0) throw new IOException("empty .omanim");
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment clip = AnimClipAbi.cm_clip_read(arena.allocateFrom(ValueLayout.JAVA_BYTE, bytes), bytes.length,
                MemorySegment.NULL);
            if (clip.equals(MemorySegment.NULL)) throw new IOException(lastError());
            return new AnimClipDocument(clip);
        }
    }

    @Override
    public void close() {
        cleanable.clean();
    }

    /** The {@code cm_clip}, for other bindings that take one. Keep this document reachable for the call. */
    public MemorySegment nativeHandle() {
        MemorySegment h = state.handle;
        if (h == null) throw new IllegalStateException("AnimClipDocument is closed");
        return h;
    }

    // --- Header ----------------------------------------------------------------------------------

    public String name() {
        return string(AnimClipAbi.cm_clip_get_string(nativeHandle(), AnimClipAbi.CM_FIELD_NAME));
    }

    public void setName(String name) {
        setString(AnimClipAbi.CM_FIELD_NAME, name);
    }

    public AnimLayerMeta.LayerType layerType() {
        return AnimLayerMeta.LayerType.fromString(
            string(AnimClipAbi.cm_clip_get_string(nativeHandle(), AnimClipAbi.CM_FIELD_LAYER_TYPE)));
    }

    public void setLayerType(AnimLayerMeta.LayerType type) {
        setString(AnimClipAbi.CM_FIELD_LAYER_TYPE, type.name());
    }

    public Header header() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = cm_header.allocate(arena);
            check(AnimClipAbi.cm_clip_header_get(nativeHandle(), h));
            return new Header(cm_header.get_fps(h), cm_header.get_duration(h), cm_header.get_loop(h) != 0,
                cm_header.get_has_layer(h) != 0, cm_header.get_fade_in(h), cm_header.get_fade_out(h),
                cm_header.get_priority(h));
        }
    }

    public void setHeader(Header header) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = cm_header.allocate(arena);
            cm_header.set_fps(h, header.fps());
            cm_header.set_duration(h, header.duration());
            cm_header.set_loop(h, header.loop() ? 1 : 0);
            cm_header.set_has_layer(h, header.hasLayer() ? 1 : 0);
            cm_header.set_fade_in(h, header.fadeInSeconds());
            cm_header.set_fade_out(h, header.fadeOutSeconds());
            cm_header.set_priority(h, header.priority());
            check(AnimClipAbi.cm_clip_header_set(nativeHandle(), h));
        }
    }

    /** The overlay mask (part names; empty = every part). */
    public List<String> mask() {
        MemorySegment h = nativeHandle();
        List<String> out = new ArrayList<>();
        for (int i = 0; i < AnimClipAbi.cm_clip_mask_count(h); i++) out.add(string(AnimClipAbi.cm_clip_mask_get(h, i)));
        return List.copyOf(out);
    }

    public void setMask(List<String> parts) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment array = arena.allocate(ADDR, Math.max(1, parts.size()));
            for (int i = 0; i < parts.size(); i++) array.setAtIndex(ADDR, i, arena.allocateFrom(parts.get(i)));
            check(AnimClipAbi.cm_clip_mask_set(nativeHandle(), array, parts.size()));
        }
    }

    // --- Tracks, events, curves ------------------------------------------------------------------

    public List<Track> tracks() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = nativeHandle();
            List<Track> out = new ArrayList<>();
            MemorySegment id = arena.allocate(ADDR), name = arena.allocate(ADDR), role = arena.allocate(ADDR);
            MemorySegment bone = arena.allocate(I32), count = arena.allocate(I32);
            for (int i = 0; i < AnimClipAbi.cm_clip_track_count(h); i++) {
                check(AnimClipAbi.cm_clip_track_get(h, i, id, name, role, bone, count));
                int n = count.get(I32, 0);
                MemorySegment keys = cr_key.allocate(arena, Math.max(1, n));
                check(AnimClipAbi.cm_clip_track_keys(h, i, keys, n));
                List<Key> list = new ArrayList<>(n);
                for (long o = 0; o < cr_key.BYTES * n; o += cr_key.BYTES) {
                    list.add(new Key(cr_key.get_time(keys, o), vector(keys, o + cr_key.pos), vector(keys, o + cr_key.rot_deg),
                        vector(keys, o + cr_key.scale), cr_key.get_easing(keys, o)));
                }
                String r = string(role.get(ADDR, 0));
                out.add(new Track(string(id.get(ADDR, 0)), string(name.get(ADDR, 0)), r.isEmpty() ? null : r,
                    bone.get(I32, 0) != 0, list));
            }
            return List.copyOf(out);
        }
    }

    /** Adds or replaces a track (by role, or else by part id); returns its index. */
    public int setTrack(Track track) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment keys = cr_key.allocate(arena, Math.max(1, track.keys().size()));
            long o = 0;
            for (Key k : track.keys()) {
                cr_key.set_time(keys, o, k.time());
                put(keys, o + cr_key.pos, k.position());
                put(keys, o + cr_key.rot_deg, k.rotationDeg());
                put(keys, o + cr_key.scale, k.scale());
                cr_key.set_easing(keys, o, k.easing());
                o += cr_key.BYTES;
            }
            return check(AnimClipAbi.cm_clip_track_set(nativeHandle(), cstr(arena, track.partId()), cstr(arena, track.partName()),
                cstr(arena, track.role()), track.bone() ? 1 : 0, keys, track.keys().size()));
        }
    }

    /** The events, in time order. */
    public List<Notify> notifies() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment h = nativeHandle();
            List<Notify> out = new ArrayList<>();
            MemorySegment name = arena.allocate(ADDR), payload = arena.allocate(ADDR);
            MemorySegment time = arena.allocate(F32), duration = arena.allocate(F32);
            for (int i = 0; i < AnimClipAbi.cm_clip_notify_count(h); i++) {
                check(AnimClipAbi.cm_clip_notify_get(h, i, name, time, duration, payload));
                String json = string(payload.get(ADDR, 0));
                out.add(new Notify(string(name.get(ADDR, 0)), time.get(F32, 0), duration.get(F32, 0), json.isEmpty() ? null : json));
            }
            return List.copyOf(out);
        }
    }

    /** Inserts in time order; returns the new index. */
    public int addNotify(Notify notify) {
        try (Arena arena = Arena.ofConfined()) {
            return check(AnimClipAbi.cm_clip_notify_add(nativeHandle(), cstr(arena, notify.name()), notify.time(),
                notify.durationSeconds(), cstr(arena, notify.payloadJson())));
        }
    }

    /** Adds or replaces a float curve; returns its index. */
    public int setCurve(Curve curve) {
        try (Arena arena = Arena.ofConfined()) {
            return check(AnimClipAbi.cm_clip_curve_set(nativeHandle(), cstr(arena, curve.name()), keys(arena, curve.keys()),
                curve.keys().size()));
        }
    }

    /** Adds or replaces the weights of a shape key, named by the curve; returns its index. */
    public int setMorphTrack(Curve track) {
        try (Arena arena = Arena.ofConfined()) {
            return check(AnimClipAbi.cm_clip_morph_set(nativeHandle(), cstr(arena, track.name()), keys(arena, track.keys()),
                track.keys().size()));
        }
    }

    private static MemorySegment keys(Arena arena, List<CurveKey> keys) {
        MemorySegment out = cm_curve_key.allocate(arena, Math.max(1, keys.size()));
        long o = 0;
        for (CurveKey key : keys) {
            cm_curve_key.set_time(out, o, key.time());
            cm_curve_key.set_value(out, o, key.value());
            cm_curve_key.set_in_tangent(out, o, key.inTangent());
            cm_curve_key.set_out_tangent(out, o, key.outTangent());
            cm_curve_key.set_interp(out, o, key.interp().ordinal());
            o += cm_curve_key.BYTES;
        }
        return out;
    }

    public int addMarker(SyncMarker marker) {
        try (Arena arena = Arena.ofConfined()) {
            return check(AnimClipAbi.cm_clip_marker_add(nativeHandle(), cstr(arena, marker.name()), marker.time()));
        }
    }

    public void setRootMotion(RootMotion rootMotion) {
        int axes = 0;
        for (RootAxis a : rootMotion.axes()) axes |= 1 << a.ordinal();
        try (Arena arena = Arena.ofConfined()) {
            check(AnimClipAbi.cm_clip_root_motion_set(nativeHandle(), cstr(arena, rootMotion.joint()), axes));
        }
    }

    /** A copy whose role tracks address the character's joints (role tracks the character lacks are dropped). */
    public Bound bindRoles(CharacterDefinition character) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment dropped = arena.allocate(I32);
            MemorySegment bound = AnimClipAbi.cm_clip_bind_roles(nativeHandle(), character.nativeHandle(), dropped);
            return new Bound(adopt(bound), dropped.get(I32, 0));
        } finally {
            Reference.reachabilityFence(character);
        }
    }

    // --- Marshalling -----------------------------------------------------------------------------

    private void setString(int field, String value) {
        try (Arena arena = Arena.ofConfined()) {
            check(AnimClipAbi.cm_clip_set_string(nativeHandle(), field, cstr(arena, value)));
        }
    }

    private static Vector3f vector(MemorySegment s, long o) {
        return new Vector3f(s.get(F32, o), s.get(F32, o + 4), s.get(F32, o + 8));
    }

    private static void put(MemorySegment s, long o, Vector3fc v) {
        s.set(F32, o, v.x());
        s.set(F32, o + 4, v.y());
        s.set(F32, o + 8, v.z());
    }

    private static MemorySegment cstr(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s);
    }

    private static String string(MemorySegment text) {
        return Objects.requireNonNullElse(NativeApi.text(text), "");
    }

    private static String lastError() {
        return NativeApi.text(AnimClipAbi.cm_last_error());
    }

    /** What a call returned, unless that is an error. */
    private static int check(int result) {
        if (result < 0) throw new IllegalArgumentException(lastError());
        return result;
    }
}
