package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.UiDiagnostic.Code;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiSpriteSheet;
import com.openmason.engine.format.omui.UiValue;

/** Sprite sheet files ({@code <id>.sprites.json}, ui-sprites.md section 1): native ({@code ui_author/src/sprites.cpp}). */
public final class SpriteSheetCodec {

    private SpriteSheetCodec() {
    }

    /** @throws UiFormatException when anything is wrong with it */
    public static UiSpriteSheet read(byte[] bytes, String entry) throws UiFormatException {
        UiDiagnostics d = new UiDiagnostics();
        UiSpriteSheet sheet = read(bytes, entry, d);
        if (sheet == null) {
            d.error(Code.MALFORMED_JSON, entry, "", "Not a sprite sheet");
        }
        d.throwIfErrors("Sprite sheet " + entry);
        return sheet;
    }

    /** What could be read of it; null when it is not JSON. */
    public static UiSpriteSheet read(byte[] bytes, String entry, UiDiagnostics d) {
        return NativeAuthor.find(UiSpriteSheet.class, d, "sprites_read", bytes, entry);
    }

    /** The sheet as its file holds it. */
    public static UiValue.Obj encode(UiSpriteSheet sheet) {
        return NativeAuthor.ask(UiValue.class, "sprites_encode", sheet);
    }

    public static byte[] write(UiSpriteSheet sheet) {
        return NativeAuthor.ask(byte[].class, "sprites_write", sheet);
    }
}
