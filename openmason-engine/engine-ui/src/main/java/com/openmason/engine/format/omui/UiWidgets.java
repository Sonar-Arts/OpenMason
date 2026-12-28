package com.openmason.engine.format.omui;

/**
 * Built-in widget types schema 1.0 knows and the newest descriptor version of each. Property
 * descriptors and their validation belong to #287; the format only checks that a node's type
 * exists and that its {@code typeVersion} is not newer than this reader.
 *
 * <p>The version-one set is what the pause and furnace pilots need (#283 contracts), plus
 * {@code Instance} for component instances. Namespaced types ({@code game:CrucibleView})
 * are host widgets and must be declared in the manifest's {@code providers}, unless the document
 * uses a legacy bare alias a game registered for one ({@link UiVocabulary}, #384).
 */
public final class UiWidgets {

    private UiWidgets() {
    }

    public static boolean isBuiltIn(String type) {
        return Vocabulary.get().widgets().containsKey(type);
    }

    /** The highest version of a built-in type this build reads, 0 for a type that is not built in. */
    public static int supportedVersion(String type) {
        Vocabulary.Widget w = Vocabulary.get().widgets().get(type);
        return w == null ? 0 : w.version();
    }

    /** The feature a document needs to use {@code type}, or null. */
    public static String requiredFeature(String type) {
        Vocabulary.Widget w = Vocabulary.get().widgets().get(type);
        return w == null ? null : w.feature();
    }

    /** Whether {@code type} is a game's widget ({@code ns:Name}). */
    public static boolean isNamespaced(String type) {
        return type.indexOf(':') >= 0;
    }
}
