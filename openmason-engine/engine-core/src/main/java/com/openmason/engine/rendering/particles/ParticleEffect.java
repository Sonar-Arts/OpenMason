package com.openmason.engine.rendering.particles;

/**
 * One kind of particle of an {@link FxSystem}, to throw on its own ({@link ParticleSystem#burst}) or to hang on an emitter
 * ({@link ParticleSystem#createEmitter}). What it looks like and does is in the system's file.
 */
public final class ParticleEffect {

    final FxSystem fx;
    /** Its place among the document's effects. */
    final int index;
    private final String name;

    ParticleEffect(FxSystem fx, int index, String name) {
        this.fx = fx;
        this.index = index;
        this.name = name;
    }

    /** Unique within its system. */
    public String name() {
        return name;
    }

    @Override
    public String toString() {
        return fx.id() + "/" + name;
    }
}
