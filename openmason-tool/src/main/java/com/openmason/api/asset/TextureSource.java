package com.openmason.api.asset;

/**
 * The texture that is open, as a service (#88): what an asset kind's texture export reads. Published by the editor in its
 * {@code ServiceRegistry}. Since the Texture Editor is the C++ editor's (#208) that is the one the {@code tex_*} tools have
 * active.
 */
@FunctionalInterface
public interface TextureSource {

    /** The saved {@code .omt} that is open, or null (unsaved, or a PNG session). */
    String currentOmtPath();
}
