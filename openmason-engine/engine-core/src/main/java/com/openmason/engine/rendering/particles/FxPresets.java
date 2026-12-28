package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.omfx.OmfxDocument;

import java.util.List;

/**
 * Built-in composite effects made of the {@link ParticleLibrary.Presets}: what an {@link FxSystem} adds over one
 * effect — layers, a timeline, exposed parameters, events between emitters and to the host, a light and sounds.
 * Sound names are free-form here (no {@code sounds[]} definitions): the host resolves them.
 */
public final class FxPresets {

    private FxPresets() {
    }

    /**
     * Fire, embers and a smoke column that comes in once the fire has caught, with a warm flickering light.
     * Parameter {@code intensity} (1) scales emission and the light; {@code tint} colours the flames.
     */
    public static final FxSystem CAMPFIRE = system("campfire");

    /**
     * A one-shot blast: fireballs, sparks and debris at once, a flash that dies in 0.6 s. Debris landing kicks up
     * dust and (sometimes) reports {@code debris-land} to the host with a {@code debris-hit} sound. Parameter
     * {@code scale} (1) scales size, speed and the flash; {@code debrisTint} colours the debris like the blasted
     * block. Raise {@code shockwave} for an extra ring of dust.
     */
    public static final FxSystem EXPLOSION = system("explosion");

    /**
     * A rocket that climbs and bursts into stars where it burns out: the burst is an FX event (rocket DEATH →
     * stars), forwarded to the host as {@code boom} with a {@code firework-boom} sound — unlike
     * {@link ParticleLibrary.Presets#FIREWORK}, whose burst is a plain sub-emitter the game never hears about.
     * Parameter {@code color} tints the stars.
     */
    public static final FxSystem FIREWORK = system("firework");

    /** Every built-in FX system. */
    public static final List<FxSystem> ALL = NativePresets.SYSTEMS.stream().map(OmfxDocument::system).toList();

    private static FxSystem system(String name) {
        return NativePresets.SYSTEMS.stream().filter(d -> d.id().equals(name)).findFirst().orElseThrow().system();
    }
}
