package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omui.UiSpriteSheet;
import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.List;
import java.util.Objects;
import java.util.function.Function;
import java.util.stream.Stream;

/**
 * Which texture a sprite sheet draws from (#294). The binding is the sheet row's
 * {@code requires}: the one {@code texture} or {@code image} row it requires. Ids live in rows,
 * so a rename ({@code RelinkOperations.rename}) or an import remap ({@code -imported}) that
 * rewrites rows keeps every sheet bound without editing sheet bytes.
 *
 * <p>The sheet's own {@code texture} field records the id it was authored against. It is used
 * only when the row requires no texture at all and that id is a texture row of the same table
 * (a hand-made document); the binding then carries a warning, because embedding the sheet would
 * leave the texture behind.
 *
 * @param texture  the bound texture id, or null when unbound
 * @param problem  why the binding is missing or questionable, or null
 * @param fatal    true when there is no usable texture
 */
public record SpriteBinding(String texture, String problem, boolean fatal) {

    /**
     * @param sheetId the sprites row
     * @param sheet   nullable: not at hand
     * @param rows    the table the sheet resolves through ({@code id → row}, null when absent)
     */
    public static SpriteBinding of(String sheetId, UiSpriteSheet sheet, Function<String, AssetRow> rows) {
        AssetRow row = rows.apply(sheetId);
        String authored = sheet == null ? null : sheet.texture();
        List<AssetRow> needed = Stream.concat(Stream.of(sheetId), Stream.concat(Stream.ofNullable(authored),
                row == null ? Stream.empty() : row.requires().stream())).distinct().map(rows).filter(Objects::nonNull).toList();
        return NativeAuthor.ask(SpriteBinding.class, "sprite_binding", sheetId, authored, needed);
    }
}
