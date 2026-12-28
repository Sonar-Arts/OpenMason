package com.openmason.engine.ui.assets.export;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency.Kind;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.io.WireTypes;
import com.openmason.engine.ui.assets.NativeSources;
import com.openmason.engine.ui.assets.Resolution;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Sprite checks before export (#294). Every sprite sheet the document lists must parse, be bound
 * to one texture of the document's table ({@link SpriteBinding}: at runtime everything resolves
 * through that one table) and fit that texture. Every {@code <sheet>#<name>} the document and the components it carries
 * use must name a region or skin that exists and lies inside the texture.
 *
 * <p>Errors (blocking): an unreadable sheet, an unlisted or unresolvable texture, a referenced
 * name the sheet lacks, a referenced region outside its texture or with a slice that no longer
 * fits. A component may embed its own sheet (and texture) for references the host's table does
 * not list; those resolve at runtime through the component's table and are checked the same way.
 * Warnings: a texture whose size changed since the regions were authored, problems in
 * regions nothing references, a sheet bound only through its authored texture id (its row does
 * not {@code require} it, so embedding the sheet would leave it behind).
 */
public final class SpriteChecks {

    private SpriteChecks() {
    }

    /** The export's sprite findings for an editor document (its own references only). */
    public static List<UiDiagnostic> check(OmuiArchive doc, Resolution resolution) {
        if (doc.dependencies().entries().stream().noneMatch(d -> d.kind() == Kind.SPRITES)) {
            return List.of();
        }
        Map<String, UiBytes> assets = new HashMap<>();
        resolution.assets().forEach((id, a) -> {
            if (a.kind() == Kind.SPRITES || a.kind() == Kind.TEXTURE || a.kind() == Kind.IMAGE) {
                assets.put(id, a.bytes());
            }
        });
        return NativeSources.of(List.of()).ask(WireTypes.DIAGNOSTICS, "sprite_check", doc, assets);
    }
}
