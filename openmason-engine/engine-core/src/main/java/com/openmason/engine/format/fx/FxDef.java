package com.openmason.engine.format.fx;

import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;

/**
 * An FX that plays on an event of an asset. Of several for one event all play.
 *
 * @param event           what it plays for
 * @param fx              its id, as the game names it ({@code mygame:campfire})
 * @param offsetX         where it plays, in blocks from where the event is reported (the middle of a block, the feet of an entity)
 * @param params          the parameters of the FX it gives another value than their default, in the order of the file
 * @param tintFromTexture whether the FX gets a colour of the asset's picture (debris looks like the block it came from)
 */
public record FxDef(String event, String fx, float offsetX, float offsetY, float offsetZ, Map<String, FxParamValue> params,
                    boolean tintFromTexture) {

    public FxDef {
        Objects.requireNonNull(event, "event");
        Objects.requireNonNull(fx, "fx");
        params = Collections.unmodifiableMap(new LinkedHashMap<>(params));
    }

    /** One that plays where the event is, as it is. */
    public static FxDef of(String event, String fx) {
        return new FxDef(event, fx, 0f, 0f, 0f, Map.of(), false);
    }
}
