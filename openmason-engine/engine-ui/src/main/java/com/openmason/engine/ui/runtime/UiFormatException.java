package com.openmason.engine.ui.runtime;

import java.io.IOException;
import java.io.Serial;
import java.util.List;

/** A document could not be read or imported. Carries every {@link UiFinding}, not just the first. */
public final class UiFormatException extends IOException {

    @Serial
    private static final long serialVersionUID = 1L;

    private final transient List<UiFinding> findings;

    public UiFormatException(String what, List<UiFinding> findings) {
        super(UiFinding.summary(what, findings));
        this.findings = List.copyOf(findings);
    }

    public List<UiFinding> findings() {
        return findings;
    }
}
