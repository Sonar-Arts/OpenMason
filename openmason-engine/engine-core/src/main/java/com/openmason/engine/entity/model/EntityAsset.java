package com.openmason.engine.entity.model;

import com.openmason.engine.format.fx.FxData;
import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.rig.RigClip;

import java.util.Map;

/**
 * A loaded entity: a model for each appearance variant and a clip for each state, by names its author chose, with the sounds and
 * effects its container declares. It never changes. Two are equal only when they are the same one, so a map may be keyed by it.
 * {@link EntityModelLoader} makes it; it says nothing about which entity it is.
 */
public final class EntityAsset {

    /** The variant every asset has, used when a requested name is unknown. */
    public static final String DEFAULT_VARIANT = "Default";

    private final String objectId;
    private final Map<String, EntityGeometry> variants;
    private final Map<String, RigClip> clips;
    private final SoundData sounds;
    private final Map<String, byte[]> soundBytes;
    private final FxData fx;
    private final byte[] character;

    /**
     * @param objectId   what a registry finds it by ({@code mygame:cow})
     * @param sounds     sound bindings, or null
     * @param soundBytes embedded sound samples by the file name of their archive entry
     * @param fx         FX bindings, or null
     * @param character  {@code .omchar} bytes, or null
     */
    public EntityAsset(String objectId, Map<String, EntityGeometry> variants, Map<String, RigClip> clips, SoundData sounds,
                       Map<String, byte[]> soundBytes, FxData fx, byte[] character) {
        this.objectId = objectId;
        this.variants = Map.copyOf(variants);
        this.clips = Map.copyOf(clips);
        this.sounds = sounds;
        this.soundBytes = Map.copyOf(soundBytes);
        this.fx = fx;
        this.character = character;
    }

    /** Models and clips alone (a block's, a test's). */
    public EntityAsset(String objectId, Map<String, EntityGeometry> variants, Map<String, RigClip> clips) {
        this(objectId, variants, clips, null, Map.of(), null, null);
    }

    public String objectId() {
        return objectId;
    }

    public Map<String, EntityGeometry> variants() {
        return variants;
    }

    /** By state name. */
    public Map<String, RigClip> clips() {
        return clips;
    }

    public SoundData sounds() {
        return sounds;
    }

    public FxData fx() {
        return fx;
    }

    /** The {@code .omchar} bytes, or null; shared, never modify them. */
    public byte[] character() {
        return character;
    }

    public boolean hasCharacter() {
        return character != null && character.length > 0;
    }

    /** The model of a variant, whatever the case of its name; the default one's when there is no such variant. */
    public EntityGeometry geometryFor(String variantName) {
        if (variantName != null) {
            for (Map.Entry<String, EntityGeometry> e : variants.entrySet()) {
                if (e.getKey().equalsIgnoreCase(variantName)) return e.getValue();
            }
        }
        return variants.get(DEFAULT_VARIANT);
    }

    /** The clip of a state, or null when it has none (or {@code stateName} is null). */
    public RigClip clipFor(String stateName) {
        return stateName == null ? null : clips.get(stateName);
    }

    /** An embedded sound sample by file name, or null. */
    public byte[] soundBytesFor(String filename) {
        return soundBytes.get(filename);
    }
}
