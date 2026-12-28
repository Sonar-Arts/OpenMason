package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;

/**
 * Structural validation of a decoded {@link OmuiArchive}. Runs on every read and before
 * every write, so an invalid document can neither be loaded nor saved. Widget property
 * descriptors, selector matching and graph typing are validated by their owning runtime
 * issues (#287, #291); this layer guarantees identity, references and syntax.
 */
public final class OmuiValidator {

    private OmuiValidator() {
    }

    public static List<UiDiagnostic> validate(OmuiArchive archive) {
        return NativeAuthor.ask(WireTypes.DIAGNOSTICS, "omui_validate", archive);
    }

    /** The features of {@code requires} this build does not support, as errors. */
    static List<UiDiagnostic> unsupported(List<String> requires) {
        return NativeAuthor.ask(WireTypes.DIAGNOSTICS, "check_features", requires);
    }
}
