package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omui.UiDependency.Kind;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.spi.Formats;

import java.util.ArrayList;
import java.util.List;

/**
 * File conventions per dependency kind. One layout is used everywhere a shared asset lives by
 * convention — project UI folder, packaged game resources, resource packs and archive
 * {@code assets/}: {@code <namespace>/<path><extension>}, so {@code stonebreak:ui/textures/panel}
 * is {@code stonebreak/ui/textures/panel.omt}. Extensions are tried in the listed order, which
 * makes convention lookup deterministic when two files would match.
 */
public final class AssetKinds {

    private AssetKinds() {
    }

    /**
     * Accepted file extensions for {@code kind}, preferred first. Textures: every registered texture
     * container (a game's OMT wrapper, #88, e.g. {@code .sbt}) before a bare {@code .omt}.
     */
    public static List<String> extensions(Kind kind) {
        return switch (kind) {
            case TEXTURE -> textureExtensions();
            case SPRITES -> List.of(".sprites.json");
            case IMAGE -> List.of(".png");
            case COMPONENT -> List.of(".omui");
            case STYLESHEET -> List.of(".uss.json");
            case SCRIPT -> List.of(".lua");
            case FONT -> List.of(".ttf", ".otf");
            case SOUND -> List.of(".ogg", ".wav");
        };
    }

    private static List<String> textureExtensions() {
        List<String> out = new ArrayList<>(Formats.textureContainerExtensions());
        if (!out.contains(".omt")) {
            out.add(".omt");
        }
        return List.copyOf(out);
    }

    /**
     * Convention-relative file for {@code id}: {@code <namespace>/<path><extension>}, with the extension {@code hint}
     * (nullable) has, else the kind's preferred one. Native.
     */
    public static String fileName(String id, Kind kind, String hint) {
        return NativeAuthor.ask(String.class, "asset_file", id, kind, hint, Formats.textureContainerExtensions());
    }

    /** Every convention-relative candidate for {@code id}, in lookup order. */
    public static List<String> candidates(String id, Kind kind) {
        String base = id.replace(':', '/');
        return extensions(kind).stream().map(ext -> base + ext).toList();
    }
}
