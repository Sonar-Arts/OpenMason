package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.UiRuntimeDiagnostic;

import java.util.Objects;

/**
 * Something a scope noticed at run time that an author or host developer should see (#289):
 * a failed or mistyped action result, a callback that threw, a completion that arrived for a
 * screen, world or document revision that no longer exists. The runtime turns these into
 * element diagnostics; they never throw into the frame.
 */
public record UiProblem(Kind kind, CallSite site, String message) {

    public enum Kind {
        ACTION_FAILED,
        RESULT_MISMATCH,
        CALLBACK_FAILED,
        CANCEL_HOOK_FAILED,
        /** A completion for a closed scope, an older document revision or an earlier world; dropped. */
        STALE_COMPLETION,
        INVALID_EDIT
    }

    public UiProblem {
        Objects.requireNonNull(kind, "kind");
        Objects.requireNonNull(site, "site");
        Objects.requireNonNull(message, "message");
    }

    /** What the native scope reported as a finding of its document; empty for findings about something else. */
    static java.util.Optional<UiProblem> of(UiRuntimeDiagnostic d, String documentId) {
        Kind kind = switch (d.code()) {
            case ACTION_FAILED -> Kind.ACTION_FAILED;
            case ACTION_RESULT_MISMATCH -> Kind.RESULT_MISMATCH;
            case ACTION_CALLBACK_FAILED -> d.message().contains("callback: ") ? Kind.CALLBACK_FAILED : Kind.CANCEL_HOOK_FAILED;
            case STALE_COMPLETION -> Kind.STALE_COMPLETION;
            case INVALID_EDIT -> Kind.INVALID_EDIT;
            default -> null;
        };
        return kind == null ? java.util.Optional.empty()
            : java.util.Optional.of(new UiProblem(kind, new CallSite(documentId, d.element(), CallSite.Origin.HOST), d.message()));
    }

    @Override
    public String toString() {
        return kind + " at " + site.describe() + ": " + message;
    }
}
