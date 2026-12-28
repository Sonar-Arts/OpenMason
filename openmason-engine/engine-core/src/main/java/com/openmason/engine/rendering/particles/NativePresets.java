package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.omfx.OmfxDocument;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.lang.foreign.MemorySegment;
import java.util.List;
import java.util.Map;

/** The native library's effects and FX systems ({@code mfx_presets}), read once. */
final class NativePresets {

    static final Map<String, ParticleEffect> EFFECTS;
    static final List<OmfxDocument> SYSTEMS;

    static {
        FxWire.Reader in = new FxWire.Reader(ParticleApi.take(arena -> (MemorySegment) ParticleApi.PRESETS.invokeExact()));
        EFFECTS = FxWire.effects(in, name -> null);
        // Systems play the very objects of the effect presets.
        SYSTEMS = in.list(r -> FxWire.document(r, e -> e.equals(EFFECTS.get(e.name())) ? EFFECTS.get(e.name()) : e));
    }

    private NativePresets() {
    }
}
