package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;
import java.util.Map;

/**
 * The reference rule of #287, and the checks that keep it honest.
 *
 * <p><b>Identity references use stable node ids</b> (element keys at runtime): clip tracks
 * ({@code target}), graph nodes ({@code props.target}), instance overrides, slot hosts, binding
 * owners, and script lookups by key ({@code ui.get("resume")}, #292). Renaming or reparenting a
 * node never breaks them.
 *
 * <p><b>{@code #name} is a style handle.</b> Selectors and {@code ui.q("#name")} match it, so
 * renaming a node changes what they select. {@link #renameImpact} lists every such use: the
 * sheet rules it can rewrite for the editor, and the script mentions it never rewrites (Lua is
 * never rewritten, #285) but reports so the author can.
 */
public final class UiReferences {

    /** Where an identity reference lives. */
    public enum Kind { CLIP_TRACK, GRAPH_TARGET, OVERRIDE, STATE_MACHINE }

    /**
     * @param where     {@code animations/open#tracks/0}, {@code graphs/behaviors#nodes/on_resume}
     * @param targetKey the element key it must resolve to in an instance of the document
     */
    public record Reference(Kind kind, String where, String targetKey) {
    }

    /**
     * Uses of a node's {@code #name} that a rename affects.
     *
     * @param rewrittenSheets in-archive sheets with {@code #old} replaced by {@code #new} in selectors
     * @param ruleChanges     {@code sheetId#rules/i} of every rewritten rule
     * @param scriptMentions  {@code scriptId:line} of every {@code "#old"} string in Lua (not rewritten)
     */
    public record RenameImpact(String oldName, String newName, Map<String, UiStyleSheet> rewrittenSheets,
                               List<String> ruleChanges, List<String> scriptMentions) {
    }

    private UiReferences() {
    }

    /** Every identity reference the document's own parts make (clips, state machines, graphs, overrides). */
    public static List<Reference> identityReferences(OmuiArchive doc) {
        return NativeAuthor.ask(WireTypes.list(Reference.class), "references", doc);
    }

    /**
     * Identity references of {@code ui}'s document that do not resolve to an element of the
     * running instance, as diagnostics. Empty after any rename or reparent.
     */
    public static List<UiRuntimeDiagnostic> unresolved(UiDocumentInstance ui) {
        return NativeAuthor.ask(WireTypes.list(UiRuntimeDiagnostic.class), "unresolved_references", ui.document(),
            ui.elements().stream().map(UiElement::key).toList());
    }

    /** What renaming the node {@code nodeId} to {@code newName} affects in {@code doc}. */
    public static RenameImpact renameImpact(OmuiArchive doc, String nodeId, String newName) {
        return NativeAuthor.ask(RenameImpact.class, "rename_impact", doc, nodeId, newName);
    }
}
