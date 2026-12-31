package com.openmason.engine.rig;

import com.openmason.engine.abi.AnimClipAbi;
import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.oma.AnimLayerMeta;

import java.io.IOException;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.ref.Reference;
import java.util.ArrayList;
import java.util.List;

/**
 * An animation clip as a rig plays it ({@code cr_clip}), with what its {@code .omanim} says about it. It never changes and any thread
 * may play it; the native clip goes when nothing refers to this object any more.
 */
public final class RigClip {

    private final AnimClipDocument document;
    private final MemorySegment handle;
    private final String name;
    private final float fps, duration;
    private final boolean loop;
    private final AnimLayerMeta layer;

    private RigClip(AnimClipDocument document, boolean loop) {
        CendaRig.requireAvailable();
        MemorySegment made = AnimClipAbi.cm_clip_to_rig(document.nativeHandle(), loop ? 1 : 0);
        if (made.equals(MemorySegment.NULL)) throw new IllegalArgumentException(NativeApi.text(AnimClipAbi.cm_last_error()));
        this.handle = made.reinterpret(Arena.ofAuto(), RigAbi::cr_clip_destroy);
        this.document = document;
        this.loop = loop;
        this.name = document.name();
        AnimClipDocument.Header header = document.header();
        this.fps = header.fps();
        this.duration = header.duration();
        this.layer = header.hasLayer() ? new AnimLayerMeta(document.layerType(), document.mask(), header.fadeInSeconds(),
                header.fadeOutSeconds(), header.priority()) : AnimLayerMeta.base();
    }

    /** Reads an {@code .omanim}. */
    public static RigClip read(byte[] omanim) throws IOException {
        return of(AnimClipDocument.read(omanim));
    }

    /** The clip a document describes, which belongs to it from then on: never change or close it. */
    public static RigClip of(AnimClipDocument document) {
        return new RigClip(document, document.header().loop());
    }

    /** This clip, wrapping at its end or not whatever its document says. */
    public RigClip looping(boolean loop) {
        return loop == this.loop ? this : new RigClip(document, loop);
    }

    /** What it was read from, for an animation graph: its events, curves and tracks. Never change or close it. */
    public AnimClipDocument document() {
        return document;
    }

    public String name() {
        return name;
    }

    /** The frame rate it was authored at. */
    public float fps() {
        return fps;
    }

    /** Seconds. */
    public float duration() {
        return duration;
    }

    public boolean loop() {
        return loop;
    }

    /** How it mixes with others; a clip without a layer is a full-body base. */
    public AnimLayerMeta layer() {
        return layer;
    }

    MemorySegment handle() {
        return handle;
    }

    /** The ids of the tracks no joint of {@code rig} takes, by id or by name. */
    public List<String> unboundTracks(Rig rig) {
        try (Arena arena = Arena.ofConfined()) {
            int n = AnimClipAbi.cm_clip_unbound(document.nativeHandle(), rig.handle(), MemorySegment.NULL, 0);
            if (n <= 0) return List.of();
            MemorySegment ids = arena.allocate(ValueLayout.ADDRESS, n);
            AnimClipAbi.cm_clip_unbound(document.nativeHandle(), rig.handle(), ids, n);
            List<String> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) out.add(NativeApi.text(ids.getAtIndex(ValueLayout.ADDRESS, i)));
            return out;
        } finally {
            Reference.reachabilityFence(rig);
        }
    }

    /** The clip's track for a rig joint, -1 when none drives it. */
    public int trackFor(Rig rig, int joint) {
        return RigAbi.cr_clip_track_for(handle, rig.handle(), joint);
    }

    /** The overlay fade envelope at {@code elapsed} unwrapped seconds, in [0,1]. */
    public float weightAt(float elapsed) {
        return RigAbi.cr_clip_weight(handle, elapsed);
    }

    /** Wraps (loop) or clamps elapsed seconds into a clip's range, as posing does. */
    public static float wrapTime(float elapsed, float duration, boolean loop) {
        CendaRig.requireAvailable();
        return RigAbi.cr_wrap_time(elapsed, duration, loop ? 1 : 0);
    }
}
