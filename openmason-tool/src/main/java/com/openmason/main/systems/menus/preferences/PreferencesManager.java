package com.openmason.main.systems.menus.preferences;

import com.openmason.engine.rendering.viewer.math.SnappingUtil;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.*;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;
import java.util.Properties;

/**
 * Manages OpenMason preferences with automatic persistence.
 * Stores settings in a properties file similar to how imgui.ini stores layout.
 */
public class PreferencesManager {
    
    private static final Logger logger = LoggerFactory.getLogger(PreferencesManager.class);
    
    private static final String PREFERENCES_FILE = "openmason-tool/preferences.properties";

    // 3D Model Editor preferences
    private static final String CAMERA_MOUSE_SENSITIVITY_KEY = "camera.mouse.sensitivity";
    private static final String CAMERA_PAN_SENSITIVITY_KEY = "camera.pan.sensitivity";
    private static final String GRID_SNAPPING_ENABLED_KEY = "viewport.grid.snapping.enabled";
    private static final String GRID_SNAPPING_INCREMENT_KEY = "viewport.grid.snapping.increment";
    private static final String GIZMO_DISPLAY_MODE_KEY = "viewport.gizmo.display.mode";

    // Texture Creator preferences
    private static final String TEXTURE_EDITOR_ROTATION_SPEED_KEY = "texture.editor.rotation.speed";
    private static final String TEXTURE_EDITOR_SKIP_TRANSPARENT_PASTE_KEY = "texture.editor.skip.transparent.paste";
    private static final String TEXTURE_EDITOR_SHAPE_FILL_MODE_KEY = "texture.editor.shape.fill.mode";
    private static final String TEXTURE_EDITOR_PALETTE_KEY = "texture.editor.palette";
    private static final String TEXTURE_EDITOR_PALETTES_JSON_KEY = "texture.editor.palettes.json";

    // Default values - 3D Model Editor
    private static final float DEFAULT_CAMERA_MOUSE_SENSITIVITY = 3.0f;
    private static final float DEFAULT_CAMERA_PAN_SENSITIVITY = 1.0f;
    private static final boolean DEFAULT_GRID_SNAPPING_ENABLED = false;
    private static final String DEFAULT_GIZMO_DISPLAY_MODE = "AUTO_SHOW_ON_SELECT";
    // Default grid snapping: Half block (0.5 units) = 2 snap positions per visual grid square
    // This provides good balance between precision and visual alignment with the 1.0 unit grid
    private static final float DEFAULT_GRID_SNAPPING_INCREMENT = SnappingUtil.SNAP_HALF_BLOCK;

    // Default values - Texture Creator
    private static final float DEFAULT_ROTATION_SPEED = 0.5f; // 0.5 degrees per pixel
    private static final boolean DEFAULT_SKIP_TRANSPARENT_PASTE = true; // Skip transparent pixels by default
    private static final boolean DEFAULT_SHAPE_FILL_MODE = true; // Filled shapes by default
    
    private static PreferencesManager instance;

    private final Properties properties;
    private final Path preferencesPath;

    /**
     * Returns the shared PreferencesManager instance.
     * All components must use this to avoid stale in-memory state
     * causing file overwrites.
     */
    public static synchronized PreferencesManager getInstance() {
        if (instance == null) {
            instance = new PreferencesManager();
        }
        return instance;
    }

    /**
     * @deprecated Use {@link #getInstance()} instead. Kept only so existing
     *             {@code new PreferencesManager()} call-sites still compile
     *             while they are migrated.
     */
    @Deprecated
    public PreferencesManager() {
        // Redirect to singleton — if the singleton already exists, reuse it.
        if (instance != null) {
            this.properties = instance.properties;
            this.preferencesPath = instance.preferencesPath;
            return;
        }
        this.properties = new Properties();
        this.preferencesPath = Paths.get(PREFERENCES_FILE);
        loadPreferences();
        instance = this;
    }
    
    /**
     * Load preferences from file. Creates default preferences if file doesn't exist.
     * Migrates legacy keys and populates missing keys with defaults.
     */
    private void loadPreferences() {
        try {
            if (Files.exists(preferencesPath)) {
                try (InputStream input = Files.newInputStream(preferencesPath)) {
                    properties.load(input);
                }
                migrateAndPopulateDefaults();
            } else {
                setDefaults();
                savePreferences();
            }
        } catch (IOException e) {
            logger.error("Failed to load preferences from: {}", preferencesPath, e);
            setDefaults();
        }
    }

    /**
     * Migrates legacy keys and ensures all expected keys exist with defaults.
     * Called after loading an existing file so new preferences added in later
     * versions are populated automatically.
     */
    private void migrateAndPopulateDefaults() {
        boolean dirty = false;

        // Migrate legacy orbit speed key
        String legacyOrbitKey = "viewportCamera.mouse.sensitivity";
        if (properties.containsKey(legacyOrbitKey) && !properties.containsKey(CAMERA_MOUSE_SENSITIVITY_KEY)) {
            properties.setProperty(CAMERA_MOUSE_SENSITIVITY_KEY, properties.getProperty(legacyOrbitKey));
            properties.remove(legacyOrbitKey);
            dirty = true;
        }

        // Populate missing keys with defaults
        dirty |= populateIfMissing(CAMERA_MOUSE_SENSITIVITY_KEY, DEFAULT_CAMERA_MOUSE_SENSITIVITY);
        dirty |= populateIfMissing(CAMERA_PAN_SENSITIVITY_KEY, DEFAULT_CAMERA_PAN_SENSITIVITY);
        dirty |= populateIfMissing(GRID_SNAPPING_ENABLED_KEY, DEFAULT_GRID_SNAPPING_ENABLED);
        dirty |= populateIfMissing(GRID_SNAPPING_INCREMENT_KEY, DEFAULT_GRID_SNAPPING_INCREMENT);
        dirty |= populateIfMissing(TEXTURE_EDITOR_ROTATION_SPEED_KEY, DEFAULT_ROTATION_SPEED);
        dirty |= populateIfMissing(TEXTURE_EDITOR_SKIP_TRANSPARENT_PASTE_KEY, DEFAULT_SKIP_TRANSPARENT_PASTE);
        dirty |= populateIfMissing(TEXTURE_EDITOR_SHAPE_FILL_MODE_KEY, DEFAULT_SHAPE_FILL_MODE);
        dirty |= populateIfMissing(GIZMO_DISPLAY_MODE_KEY, DEFAULT_GIZMO_DISPLAY_MODE);

        if (dirty) {
            savePreferences();
        }
    }

    private boolean populateIfMissing(String key, Object defaultValue) {
        if (!properties.containsKey(key)) {
            properties.setProperty(key, String.valueOf(defaultValue));
            return true;
        }
        return false;
    }
    
    /**
     * Save preferences to file.
     */
    public void savePreferences() {
        try {
            Files.createDirectories(preferencesPath.getParent());

            try (OutputStream output = Files.newOutputStream(preferencesPath)) {
                properties.store(output, "OpenMason Preferences - Generated automatically");
            }
        } catch (IOException e) {
            logger.error("Failed to save preferences to: {}", preferencesPath, e);
        }
    }

    /**
     * Migrates the preferences file by adding defaults for any missing keys
     * and removing legacy keys. Existing user values are never overwritten.
     */
    public void migrateFile() {
        migrateAndPopulateDefaults();
    }
    
    /**
     * Set default preference values.
     */
    private void setDefaults() {
        // 3D Model Editor defaults
        properties.setProperty(CAMERA_MOUSE_SENSITIVITY_KEY, String.valueOf(DEFAULT_CAMERA_MOUSE_SENSITIVITY));
        properties.setProperty(CAMERA_PAN_SENSITIVITY_KEY, String.valueOf(DEFAULT_CAMERA_PAN_SENSITIVITY));
        properties.setProperty(GRID_SNAPPING_ENABLED_KEY, String.valueOf(DEFAULT_GRID_SNAPPING_ENABLED));
        properties.setProperty(GRID_SNAPPING_INCREMENT_KEY, String.valueOf(DEFAULT_GRID_SNAPPING_INCREMENT));

        // Texture Creator defaults
        properties.setProperty(TEXTURE_EDITOR_ROTATION_SPEED_KEY, String.valueOf(DEFAULT_ROTATION_SPEED));
        properties.setProperty(TEXTURE_EDITOR_SKIP_TRANSPARENT_PASTE_KEY, String.valueOf(DEFAULT_SKIP_TRANSPARENT_PASTE));
        properties.setProperty(TEXTURE_EDITOR_SHAPE_FILL_MODE_KEY, String.valueOf(DEFAULT_SHAPE_FILL_MODE));
        properties.setProperty(GIZMO_DISPLAY_MODE_KEY, DEFAULT_GIZMO_DISPLAY_MODE);
    }
    
    // Camera Settings
    
    /**
     * Get camera mouse sensitivity setting.
     */
    public float getCameraMouseSensitivity() {
        String value = properties.getProperty(CAMERA_MOUSE_SENSITIVITY_KEY);
        if (value != null) {
            try {
                return Float.parseFloat(value);
            } catch (NumberFormatException e) {
                logger.warn("Invalid camera mouse sensitivity value: {}, using default", value);
            }
        }
        return DEFAULT_CAMERA_MOUSE_SENSITIVITY;
    }
    
    /**
     * Set camera mouse sensitivity setting.
     */
    public void setCameraMouseSensitivity(float sensitivity) {
        properties.setProperty(CAMERA_MOUSE_SENSITIVITY_KEY, String.valueOf(sensitivity));
        savePreferences();
    }

    /**
     * Get camera pan sensitivity setting.
     */
    public float getCameraPanSensitivity() {
        String value = properties.getProperty(CAMERA_PAN_SENSITIVITY_KEY);
        if (value != null) {
            try {
                return Float.parseFloat(value);
            } catch (NumberFormatException e) {
                logger.warn("Invalid camera pan sensitivity value: {}, using default", value);
            }
        }
        return DEFAULT_CAMERA_PAN_SENSITIVITY;
    }

    /**
     * Set camera pan sensitivity setting.
     */
    public void setCameraPanSensitivity(float sensitivity) {
        properties.setProperty(CAMERA_PAN_SENSITIVITY_KEY, String.valueOf(sensitivity));
        savePreferences();
    }

    /**
     * Reset camera settings to defaults.
     */
    public void resetCameraToDefaults() {
        properties.setProperty(CAMERA_MOUSE_SENSITIVITY_KEY, String.valueOf(DEFAULT_CAMERA_MOUSE_SENSITIVITY));
        properties.setProperty(CAMERA_PAN_SENSITIVITY_KEY, String.valueOf(DEFAULT_CAMERA_PAN_SENSITIVITY));
        properties.setProperty(GRID_SNAPPING_ENABLED_KEY, String.valueOf(DEFAULT_GRID_SNAPPING_ENABLED));
        properties.setProperty(GRID_SNAPPING_INCREMENT_KEY, String.valueOf(DEFAULT_GRID_SNAPPING_INCREMENT));
        properties.setProperty(GIZMO_DISPLAY_MODE_KEY, DEFAULT_GIZMO_DISPLAY_MODE);
        savePreferences();
    }

    // Gizmo Display Mode Settings

    /**
     * Get gizmo display mode (MANUAL_TOGGLE or AUTO_SHOW_ON_SELECT).
     */
    public com.openmason.engine.rendering.viewer.gizmo.GizmoDisplayMode getGizmoDisplayMode() {
        String value = properties.getProperty(GIZMO_DISPLAY_MODE_KEY);
        return com.openmason.engine.rendering.viewer.gizmo.GizmoDisplayMode.fromString(value);
    }

    /**
     * Set gizmo display mode.
     */
    public void setGizmoDisplayMode(com.openmason.engine.rendering.viewer.gizmo.GizmoDisplayMode mode) {
        properties.setProperty(GIZMO_DISPLAY_MODE_KEY, mode.name());
        savePreferences();
    }

    // Grid Snapping Settings

    /**
     * Set grid snapping enabled setting.
     */
    public void setGridSnappingEnabled(boolean enabled) {
        properties.setProperty(GRID_SNAPPING_ENABLED_KEY, String.valueOf(enabled));
        savePreferences();
    }

    /**
     * Get grid snapping increment setting.
     */
    public float getGridSnappingIncrement() {
        String value = properties.getProperty(GRID_SNAPPING_INCREMENT_KEY);
        if (value != null) {
            try {
                return Float.parseFloat(value);
            } catch (NumberFormatException e) {
                logger.warn("Invalid grid snapping increment value: {}, using default", value);
            }
        }
        return DEFAULT_GRID_SNAPPING_INCREMENT;
    }

    /**
     * Set grid snapping increment setting.
     */
    public void setGridSnappingIncrement(float increment) {
        properties.setProperty(GRID_SNAPPING_INCREMENT_KEY, String.valueOf(increment));
        savePreferences();
    }

    // Keybinds Settings

    private static final String KEYBIND_PREFIX = "keybind.";

    /**
     * Get custom keybind for an action (null if using default).
     *
     * @param actionId the action ID (e.g., "viewport.toggle_grid")
     * @return the custom keybind, or null if using default
     */
    public com.openmason.main.systems.menus.textureCreator.keyboard.ShortcutKey getKeybind(String actionId) {
        String value = properties.getProperty(KEYBIND_PREFIX + actionId);
        if (value != null) {
            try {
                return com.openmason.main.systems.menus.textureCreator.keyboard.ShortcutKey.parse(value);
            } catch (IllegalArgumentException e) {
                logger.warn("Invalid keybind for {}: {}, using default", actionId, value, e);
            }
        }
        return null; // Use default
    }

    /**
     * Set custom keybind for an action.
     *
     * @param actionId the action ID (e.g., "viewport.toggle_grid")
     * @param key      the keybind to set
     */
    public void setKeybind(String actionId, com.openmason.main.systems.menus.textureCreator.keyboard.ShortcutKey key) {
        if (key == null) {
            clearKeybind(actionId);
            return;
        }
        properties.setProperty(KEYBIND_PREFIX + actionId, key.serialize());
        savePreferences();
        logger.debug("Saved custom keybind: {} -> {}", actionId, key.serialize());
    }

    /**
     * Clear custom keybind (revert to default).
     *
     * @param actionId the action ID
     */
    public void clearKeybind(String actionId) {
        properties.remove(KEYBIND_PREFIX + actionId);
        savePreferences();
        logger.debug("Cleared custom keybind: {}", actionId);
    }

    /**
     * Load all custom keybinds into the registry on startup.
     *
     * @param registry the keybind registry to populate
     */
    public void loadKeybindsIntoRegistry(com.openmason.main.systems.keybinds.KeybindRegistry registry) {
        int loadedCount = 0;
        for (String key : properties.stringPropertyNames()) {
            if (key.startsWith(KEYBIND_PREFIX)) {
                String actionId = key.substring(KEYBIND_PREFIX.length());
                com.openmason.main.systems.menus.textureCreator.keyboard.ShortcutKey customKey = getKeybind(actionId);
                if (customKey != null) {
                    try {
                        registry.setKeybind(actionId, customKey);
                        loadedCount++;
                    } catch (IllegalArgumentException e) {
                        logger.warn("Failed to load keybind for {}: {}", actionId, e.getMessage());
                    }
                }
            }
        }
        logger.info("Loaded {} custom keybinds from preferences", loadedCount);
    }

    // Texture settings, as far as the windowless tools read them. The rest and the page are the C++ editor's (#208).

    /**
     * Get texture editor rotation speed setting.
     * Controls how many degrees of rotation per pixel of mouse movement.
     * Higher values = faster rotation.
     */
    public float getTextureEditorRotationSpeed() {
        String value = properties.getProperty(TEXTURE_EDITOR_ROTATION_SPEED_KEY);
        if (value != null) {
            try {
                return Float.parseFloat(value);
            } catch (NumberFormatException e) {
                logger.warn("Invalid rotation speed value: {}, using default", value);
            }
        }
        return DEFAULT_ROTATION_SPEED;
    }

    /**
     * Get texture editor skip transparent pixels on paste/move setting.
     * When enabled, fully transparent pixels (alpha = 0) won't overwrite existing pixels.
     * When disabled, transparent pixels will clear the destination.
     */
    public boolean getTextureEditorSkipTransparentPixelsOnPaste() {
        String value = properties.getProperty(TEXTURE_EDITOR_SKIP_TRANSPARENT_PASTE_KEY);
        if (value != null) {
            return Boolean.parseBoolean(value);
        }
        return DEFAULT_SKIP_TRANSPARENT_PASTE;
    }

    /**
     * Get texture editor palette swatches (packed RGBA ints).
     * Comma-separated hex values; what was saved before there were several palettes.
     *
     * @return list of swatch colors; empty if none persisted yet
     */
    public List<Integer> getTextureEditorPalette() {
        String value = properties.getProperty(TEXTURE_EDITOR_PALETTE_KEY);
        List<Integer> colors = new ArrayList<>();
        if (value != null && !value.trim().isEmpty()) {
            for (String hex : value.split(",")) {
                try {
                    hex = hex.trim();
                    if (!hex.isEmpty()) {
                        colors.add((int) Long.parseLong(hex, 16));
                    }
                } catch (NumberFormatException e) {
                    logger.warn("Invalid color in palette: {}", hex);
                }
            }
        }
        return colors;
    }

    /**
     * Get the saved-palettes library as a JSON string (multiple named
     * palettes + active name). Serialization handled by PalettePersistence.
     *
     * @return JSON string, or null if never persisted
     */
    public String getTextureEditorPalettesJson() {
        return properties.getProperty(TEXTURE_EDITOR_PALETTES_JSON_KEY);
    }

    /**
     * Persist the saved-palettes library JSON.
     */
    public void setTextureEditorPalettesJson(String json) {
        properties.setProperty(TEXTURE_EDITOR_PALETTES_JSON_KEY, json != null ? json : "");
        savePreferences();
    }

    /**
     * Get texture editor shape tool fill mode.
     * When true, shapes are filled. When false, shapes are outline only.
     */
    public boolean getTextureEditorShapeToolFillMode() {
        String value = properties.getProperty(TEXTURE_EDITOR_SHAPE_FILL_MODE_KEY);
        if (value != null) {
            return Boolean.parseBoolean(value);
        }
        return DEFAULT_SHAPE_FILL_MODE;
    }
}
