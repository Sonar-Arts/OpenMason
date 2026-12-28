package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.SortedSet;
import java.util.TreeSet;
import java.util.stream.Collectors;

/**
 * Optional format features (§1 of the wire contract). A document that uses one lists it in
 * the manifest's {@code requires}, so a reader that predates it refuses the document cleanly
 * ({@code UNSUPPORTED_REQUIRED_FEATURE}) instead of misreading it; a writer refuses a document
 * that uses a feature without declaring it ({@code UNDECLARED_FEATURE}).
 *
 * <p>Input, accessibility and localization metadata are ordinary widget properties (so
 * overrides and bindings reach them), but a runtime that ignored them would silently lose
 * focus order, modal trapping or a screen-reader name. Their names are therefore reserved
 * here and gated by a feature, like a widget type is (#288).
 */
public final class UiFeatures {

    /** The {@code ScrollView} widget and {@code overflow: scroll} (#287). */
    public static final String SCROLL = "ui-scroll";

    /**
     * Interaction and accessibility metadata (#288): the {@code TextField} widget, the
     * {@link #INPUT_PROPS} on any widget, and the {@code :focus-visible} / {@code :invalid}
     * pseudo-states.
     */
    public static final String INPUT = "ui-input";

    /** Localized text: the properties ({@code textKey}, {@code textArgs}, ...) (#288). */
    public static final String L10N = "ui-l10n";

    /**
     * Collection views over host data (#289): the {@code ListView} widget, whose single child is
     * the row template each item is bound to.
     */
    public static final String DATA = "ui-data";

    /**
     * Script-drawn surfaces (#292): the {@code Canvas} widget, whose content is a per-frame
     * draw-command buffer filled by its document's Lua code-behind (minigames).
     */
    public static final String CANVAS = "ui-canvas";

    /**
     * Sprite-sheet references (#294): an asset value {@code <sheet id>#<sprite>} naming one region
     * or skin of a {@code sprites} dependency. An older reader would see an unlisted id.
     */
    public static final String SPRITES = "ui-sprites";

    /**
     * UI state machines (#295): {@code animations/<id>.states.json} parts. An older reader would
     * keep them as unknown entries and never pose the document.
     */
    public static final String STATES = "ui-states";

    /**
     * Wrapped, truncated and rich label text: {@code white-space: normal | pre-wrap},
     * {@code text-overflow: ellipsis}, {@code -sb-max-lines} and the Label {@code rich} markup. An
     * older reader would draw one unwrapped line of raw markup.
     */
    public static final String TEXT = "ui-text";

    /**
     * Pointer-driven layering: {@code -sb-anchor: pointer} (the cursor layer a carried item or
     * drag ghost uses) and {@code pointer-events}. An older reader would leave the element at its
     * layout position and keep click-through elements clickable.
     */
    public static final String CURSOR = "ui-cursor";

    /**
     * Motion semantics added by #295 after documents could already carry their syntax: custom
     * {@code bezier} timing on clip keys and style transitions, and {@code transform-origin-x/y}.
     * A reader that predates them would play the named easing and rotate/scale about the centre,
     * silently. {@link #RETRO_GATED}: implied for files that use them without declaring it.
     */
    public static final String MOTION = "ui-motion";

    /**
     * Explicit paint layers (#287 {@code -sb-layer}). A reader that ignored the property would
     * paint popups and overlays in tree order, under later siblings and inside their clips.
     * {@link #RETRO_GATED}.
     */
    public static final String LAYERS = "ui-layers";

    /**
     * The Masonry house look as style (#297): {@code -sb-surface} (stone panel, button and HUD
     * surfaces on any element, or none on a {@code Button}), {@code -sb-text-effect} (a label's
     * house shadow, no shadow, or the layered title), {@code -sb-pixel-grid} (a root that keeps
     * fractional legacy geometry), {@code -sb-font-grid} (a root whose text is sized exactly
     * instead of on the house half-pixel font grid) and {@code Ndpx} lengths (device pixels the UI
     * scale never multiplies). An older reader would drop the surfaces and effects and snap the
     * layout, with only "unknown property" warnings.
     */
    public static final String MASONRY = "ui-masonry";

    /** Widget properties that need a feature, and which. */
    public static final Map<String, String> PROP_FEATURES = Vocabulary.get().propFeatures();

    /** The properties of any widget that {@link #INPUT} adds. */
    public static final Set<String> INPUT_PROPS = PROP_FEATURES.entrySet().stream()
        .filter(e -> e.getValue().equals(INPUT)).map(Map.Entry::getKey).collect(Collectors.toUnmodifiableSet());

    private UiFeatures() {
    }

    /** The feature style property {@code property} needs with {@code value}, or null. */
    public static String forStyle(String property, UiValue value) {
        return NativeAuthor.ask(String.class, "style_feature", property, value);
    }

    /** The feature widget property {@code name} needs, or null. */
    public static String forProp(String name) {
        return PROP_FEATURES.get(name);
    }

    /** Every feature {@code archive} uses, sorted. */
    public static List<String> used(OmuiArchive archive) {
        return NativeAuthor.ask(WireTypes.TEXTS, "used_features", archive);
    }

    /** {@code archive} declaring what it uses, as the writer does before it validates. */
    public static OmuiArchive withInferred(OmuiArchive archive) {
        UiManifest m = archive.manifest();
        SortedSet<String> all = new TreeSet<>(m.requires());
        return !all.addAll(used(archive)) ? archive
            : archive.withManifest(new UiManifest(m.schemaVersion(), m.documentId(), m.kind(), m.displayName(), m.uiApi(),
                m.layoutSemantics(), List.copyOf(all), m.hostApis(), m.providers(), m.unknown()));
    }
}
