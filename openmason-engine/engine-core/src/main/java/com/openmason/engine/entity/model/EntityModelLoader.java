package com.openmason.engine.entity.model;

import com.openmason.engine.rig.RigClip;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Loads entity models, whatever entity they are of: an {@link EntityAsset} from an {@link EntityModelSource} (OMO models, OMANIM
 * clips, sounds, FX), which a game takes from its own files ({@link EntityModelSource#of}). Loading needs no graphics context and
 * may happen on any thread.
 */
public final class EntityModelLoader {

    private static final Logger logger = LoggerFactory.getLogger(EntityModelLoader.class);

    private EntityModelLoader() {
    }

    // ---- one model ----

    /**
     * The model in an {@code .omo}.
     *
     * @throws IOException when it is none, has no mesh or a picture nobody can read, or when the native library is unavailable
     */
    public static EntityGeometry geometry(byte[] omo) throws IOException {
        return new EntityGeometry(omo);
    }

    // ---- an entity ----

    /** Builds the asset {@code source} describes. */
    public static EntityAsset build(EntityModelSource source) throws IOException {
        Map<String, EntityGeometry> variants = new LinkedHashMap<>();
        EntityGeometry base = geometry(source.baseModel());
        variants.put(EntityAsset.DEFAULT_VARIANT, base);
        for (Map.Entry<String, byte[]> variant : source.variantModels().entrySet()) {
            if (variant.getValue() != null) variants.put(variant.getKey(), geometry(variant.getValue()));
        }
        Map<String, RigClip> clips = new LinkedHashMap<>();
        for (Map.Entry<String, byte[]> state : source.stateClips().entrySet()) {
            if (state.getValue() == null) continue;
            RigClip clip = RigClip.read(state.getValue());
            clips.put(state.getKey(), clip);
            List<String> unbound = clip.unboundTracks(base.rig());
            if (!unbound.isEmpty()) {
                logger.warn("Entity '{}': the clip of state '{}' drives joints the model does not have: {}", source.displayName(),
                        state.getKey(), String.join(", ", unbound));
            }
        }
        return new EntityAsset(source.objectId(), variants, clips, source.sounds(), source.soundBytes(), source.fx(),
                source.character());
    }
}
