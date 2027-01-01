package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;

import java.util.List;

/** A screen that must not open on this host, with every reason. */
public final class UiActivationException extends RuntimeException {

    private final transient List<UiFinding> findings;

    public UiActivationException(String documentId, List<UiFinding> findings) {
        super("UI document " + documentId + " cannot activate on this host: "
            + findings.stream().filter(UiFinding::isError).map(UiFinding::toString).toList());
        this.findings = List.copyOf(findings);
    }

    static UiActivationException of(UiValue refusal) {
        return new UiActivationException(Wire.text(Wire.get(refusal, "id")),
            UiFinding.list(Wire.get(refusal, "findings")));
    }

    /** Every finding, errors and warnings. */
    public List<UiFinding> findings() {
        return findings;
    }
}
