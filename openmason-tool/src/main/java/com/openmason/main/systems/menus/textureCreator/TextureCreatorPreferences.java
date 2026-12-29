package com.openmason.main.systems.menus.textureCreator;

import com.openmason.main.systems.menus.preferences.PreferencesManager;

/**
 * The user's settings the texture tools read. They are changed in the C++ editor (#208).
 */
public class TextureCreatorPreferences {

    private final PreferencesManager preferencesManager;

    public TextureCreatorPreferences(PreferencesManager preferencesManager) {
        this.preferencesManager = preferencesManager;
    }

    /** Degrees a rotation turns by per pixel of mouse movement (0.1 to 2.0). */
    public float getRotationSpeed() {
        return preferencesManager.getTextureEditorRotationSpeed();
    }

    /** Whether transparent pixels leave what is below them on paste and move. */
    public boolean isSkipTransparentPixelsOnPaste() {
        return preferencesManager.getTextureEditorSkipTransparentPixelsOnPaste();
    }

    /** Whether the shape tool fills its shapes. */
    public boolean isShapeToolFillMode() {
        return preferencesManager.getTextureEditorShapeToolFillMode();
    }
}
