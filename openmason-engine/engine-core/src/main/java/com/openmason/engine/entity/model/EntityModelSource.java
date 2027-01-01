package com.openmason.engine.entity.model;

import com.openmason.engine.format.container.AssetFile;
import com.openmason.engine.format.fx.FxData;
import com.openmason.engine.format.sound.SoundData;
import com.openmason.engine.format.sound.SoundDef;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;

/**
 * The neutral input of an entity model (#88): generic engine pieces only — OMO model bytes, OMANIM
 * clip bytes, shared sound and FX data - so the engine knows no game's container format. {@link #of} takes it from a file
 * the game describes; {@link EntityModelLoader} turns it into a render-ready {@link EntityAsset}.
 *
 * @param objectId      the asset's id ({@code mygame:cow}); also the {@link EntityAsset#objectId()}
 * @param displayName   human name, for logs (may equal the id)
 * @param baseModel     the default variant's OMO bytes ({@link EntityAsset#DEFAULT_VARIANT})
 * @param variantModels further appearance variants: name → OMO bytes (insertion order kept)
 * @param stateClips    behaviour state name → OMANIM clip bytes (insertion order kept)
 * @param sounds        sound bindings, or null
 * @param soundBytes    embedded sound samples keyed by entry filename
 * @param fx            FX bindings, or null
 * @param character     the container's character definition ({@code .omchar} bytes, #153), or null - kept as bytes: the
 *                      engine reads it with {@code character.CharacterDefinition.read} when a system (graph, IK, first
 *                      person) needs it
 */
public record EntityModelSource(String objectId,
                                String displayName,
                                byte[] baseModel,
                                Map<String, byte[]> variantModels,
                                Map<String, byte[]> stateClips,
                                SoundData sounds,
                                Map<String, byte[]> soundBytes,
                                FxData fx,
                                byte[] character) {

    /** A source without a character definition. */
    public EntityModelSource(String objectId, String displayName, byte[] baseModel, Map<String, byte[]> variantModels,
                             Map<String, byte[]> stateClips, SoundData sounds, Map<String, byte[]> soundBytes, FxData fx) {
        this(objectId, displayName, baseModel, variantModels, stateClips, sounds, soundBytes, fx, null);
    }

    public EntityModelSource {
        Objects.requireNonNull(objectId, "objectId");
        Objects.requireNonNull(baseModel, "baseModel");
        displayName = displayName == null ? objectId : displayName;
        variantModels = variantModels == null ? Map.of() : java.util.Collections.unmodifiableMap(new LinkedHashMap<>(variantModels));
        stateClips = stateClips == null ? Map.of() : java.util.Collections.unmodifiableMap(new LinkedHashMap<>(stateClips));
        soundBytes = soundBytes == null ? Map.of() : Map.copyOf(soundBytes);
    }

    /** Everything a game's file for an entity has of it. A model for a state of its own is left out: states move the one model. */
    public static EntityModelSource of(AssetFile file) {
        Map<String, byte[]> variants = new LinkedHashMap<>(), clips = new LinkedHashMap<>(), samples = new LinkedHashMap<>();
        file.variants().forEach((name, model) -> variants.put(name, model.bytes()));
        for (AssetFile.State state : file.states()) {
            if (state.clip() != null) clips.put(state.name(), state.clip().bytes());
        }
        if (file.sounds() != null) {
            for (SoundDef sound : file.sounds().sounds()) {
                if (sound.isEmbedded()) samples.put(sound.filename(), file.sample(sound.filename()));
            }
        }
        return new EntityModelSource(file.id(), file.name(), file.content().bytes(), variants, clips, file.sounds(), samples,
                file.fx(), file.character() == null ? null : file.character().bytes());
    }

    /** A bare model: one variant, no clips, sounds or FX (an attachable accessory). */
    public static EntityModelSource modelOnly(String objectId, byte[] omoBytes) {
        return new EntityModelSource(objectId, objectId, omoBytes, Map.of(), Map.of(), null, Map.of(), null);
    }
}
