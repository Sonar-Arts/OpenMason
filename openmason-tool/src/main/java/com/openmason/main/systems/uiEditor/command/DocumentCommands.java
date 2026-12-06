package com.openmason.main.systems.uiEditor.command;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiArchive.UiDependencies;
import com.openmason.engine.format.omui.OmuiFormat;
import com.openmason.engine.format.omui.UiAnimationClip;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDocument;
import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.UiManifest;
import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.format.omui.UiSelectors;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiStyleSheet.StyleRule;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.main.systems.uiEditor.document.NodeLocation;
import com.openmason.main.systems.uiEditor.document.Nodes;
import com.openmason.main.systems.uiEditor.document.UiIds;
import com.openmason.main.systems.uiEditor.document.UiTree;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Document-level commands: manifest, style sheets and their rules, code-behind and script
 * sources, behavior graphs, animation clips and the dependency table.
 */
public final class DocumentCommands {

    private DocumentCommands() {
    }

    // ── manifest ────────────────────────────────────────────────────────────

    public static UiCommand setDisplayName(String name) {
        return UiCommand.of("Rename document", "displayName", ctx -> {
            UiManifest m = ctx.doc().manifest();
            ctx.setDoc(ctx.doc().withManifest(new UiManifest(m.schemaVersion(), m.documentId(), m.kind(), name,
                m.uiApi(), m.layoutSemantics(), m.requires(), m.hostApis(), m.providers(), m.unknown())));
        });
    }

    // ── component contract ──────────────────────────────────────────────────

    /**
     * Declares (or redefines, by name) a parameter of this component: what its instances may set and
     * its subtree reads as {@code .name}. A redefined parameter keeps its place unless {@code index}
     * moves it; a new one is appended or inserted at {@code index}.
     *
     * @param defaultValue the value instances start with, or null for none; it must fit {@code type}
     * @param index        position in inspector order, or negative to keep / append
     */
    public static UiCommand setComponentParam(String name, ValueType type, UiValue defaultValue, int index) {
        return UiCommand.of("Set parameter " + name, "componentParam:" + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            requireLocalName(name, "parameter");
            if (defaultValue != null && !type.accepts(defaultValue)) {
                throw new UiCommandException("The default of parameter '" + name + "' is not a " + type.wire());
            }
            List<UiDocument.Param> params = new ArrayList<>(c.params());
            int at = indexOfParam(params, name);
            UiDocument.Param next = new UiDocument.Param(name, type, defaultValue,
                at < 0 ? Map.of() : params.get(at).unknown());
            if (at >= 0) {
                params.remove(at);
            }
            int to = index < 0 ? (at < 0 ? params.size() : at) : Math.min(index, params.size());
            params.add(to, next);
            setComponent(ctx, new UiDocument.ComponentDef(params, c.events(), c.slots(), c.unknown()));
        });
    }

    public static UiCommand removeComponentParam(String name) {
        return UiCommand.of("Remove parameter " + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            List<UiDocument.Param> params = new ArrayList<>(c.params());
            int at = indexOfParam(params, name);
            if (at < 0) {
                throw new UiCommandException("This component has no parameter '" + name + "'");
            }
            params.remove(at);
            setComponent(ctx, new UiDocument.ComponentDef(params, c.events(), c.slots(), c.unknown()));
        });
    }

    /** Declares (or redefines, by name) an event this component raises, with its typed arguments. */
    public static UiCommand setComponentEvent(String name, List<UiDocument.Param> args) {
        return UiCommand.of("Set event " + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            requireLocalName(name, "event");
            java.util.Set<String> seen = new java.util.HashSet<>();
            for (UiDocument.Param a : args) {
                requireLocalName(a.name(), "event argument");
                if (!seen.add(a.name())) {
                    throw new UiCommandException("Event '" + name + "' lists argument '" + a.name() + "' twice");
                }
            }
            List<UiDocument.EventDef> events = new ArrayList<>(c.events());
            int at = -1;
            for (int i = 0; i < events.size(); i++) {
                if (events.get(i).name().equals(name)) {
                    at = i;
                }
            }
            UiDocument.EventDef next = new UiDocument.EventDef(name, args, at < 0 ? Map.of() : events.get(at).unknown());
            if (at < 0) {
                events.add(next);
            } else {
                events.set(at, next);
            }
            setComponent(ctx, new UiDocument.ComponentDef(c.params(), events, c.slots(), c.unknown()));
        });
    }

    public static UiCommand removeComponentEvent(String name) {
        return UiCommand.of("Remove event " + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            List<UiDocument.EventDef> events = new ArrayList<>(c.events());
            if (!events.removeIf(e -> e.name().equals(name))) {
                throw new UiCommandException("This component has no event '" + name + "'");
            }
            setComponent(ctx, new UiDocument.ComponentDef(c.params(), events, c.slots(), c.unknown()));
        });
    }

    /**
     * Declares (or redefines, by name) a slot: instances put children into it, and they land in
     * element {@code host} of this component, after the host's own children.
     */
    public static UiCommand setComponentSlot(String name, String host) {
        return UiCommand.of("Set slot " + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            requireLocalName(name, "slot");
            if (UiTree.find(ctx.doc().document().root(), host) == null) {
                throw new UiCommandException("Slot '" + name + "' needs an element of this component as its host; "
                    + "there is no '" + host + "'");
            }
            List<UiDocument.Slot> slots = new ArrayList<>(c.slots());
            int at = -1;
            for (int i = 0; i < slots.size(); i++) {
                if (slots.get(i).name().equals(name)) {
                    at = i;
                }
            }
            UiDocument.Slot next = new UiDocument.Slot(name, host, at < 0 ? Map.of() : slots.get(at).unknown());
            if (at < 0) {
                slots.add(next);
            } else {
                slots.set(at, next);
            }
            setComponent(ctx, new UiDocument.ComponentDef(c.params(), c.events(), slots, c.unknown()));
        });
    }

    public static UiCommand removeComponentSlot(String name) {
        return UiCommand.of("Remove slot " + name, ctx -> {
            UiDocument.ComponentDef c = requireComponent(ctx);
            List<UiDocument.Slot> slots = new ArrayList<>(c.slots());
            if (!slots.removeIf(e -> e.name().equals(name))) {
                throw new UiCommandException("This component has no slot '" + name + "'");
            }
            setComponent(ctx, new UiDocument.ComponentDef(c.params(), c.events(), slots, c.unknown()));
        });
    }

    /** The contract of a component document (an empty one when none was written yet). */
    private static UiDocument.ComponentDef requireComponent(UiEditContext ctx) throws UiCommandException {
        if (ctx.doc().manifest().kind() != UiManifest.DocumentKind.COMPONENT) {
            throw new UiCommandException("Only a component document has parameters, events and slots; '"
                + ctx.doc().manifest().documentId() + "' is a " + ctx.doc().manifest().kind().wire());
        }
        UiDocument.ComponentDef c = ctx.doc().document().component();
        return c != null ? c : new UiDocument.ComponentDef(List.of(), List.of(), List.of(), Map.of());
    }

    private static void setComponent(UiEditContext ctx, UiDocument.ComponentDef def) {
        UiDocument d = ctx.doc().document();
        ctx.setDocument(new UiDocument(d.root(), d.styleSheets(), d.codeBehind(), def, d.unknown()));
    }

    private static int indexOfParam(List<UiDocument.Param> params, String name) {
        for (int i = 0; i < params.size(); i++) {
            if (params.get(i).name().equals(name)) {
                return i;
            }
        }
        return -1;
    }

    private static void requireLocalName(String name, String what) throws UiCommandException {
        if (name == null || !OmuiFormat.LOCAL_ID.matcher(name).matches()) {
            throw new UiCommandException("'" + name + "' is not a valid " + what
                + " name (letter or _, then letters, digits, _ -; at most 64)");
        }
    }

    /**
     * Declares the host contract (or, with {@code provider}, the draw provider) {@code id} at
     * {@code version}, replacing an existing declaration of it; a null version removes it. A
     * document reads host data and calls host actions only under the contracts it declares (#327).
     */
    public static UiCommand setHostRequirement(boolean provider, String id, Integer version, boolean optional) {
        String what = provider ? "provider" : "host API";
        return UiCommand.of((version == null ? "Remove " : "Declare ") + what + " " + id, "host:" + what + ":" + id,
            ctx -> {
                if (id == null || !id.matches("[a-z0-9_.-]+:[a-z0-9_./-]+")) {
                    throw new UiCommandException("'" + id + "' is not a host contract id (namespace:name, lowercase)");
                }
                if (version != null && version < 1) {
                    throw new UiCommandException(what + " version must be 1 or more, not " + version);
                }
                UiManifest m = ctx.doc().manifest();
                List<UiManifest.HostRequirement> list = new ArrayList<>(provider ? m.providers() : m.hostApis());
                boolean had = list.removeIf(h -> h.id().equals(id));
                if (version == null && !had) {
                    throw new UiCommandException("The document declares no " + what + " " + id);
                }
                if (version != null) {
                    list.add(new UiManifest.HostRequirement(id, version, optional, Map.of()));
                }
                ctx.setDoc(ctx.doc().withManifest(new UiManifest(m.schemaVersion(), m.documentId(), m.kind(),
                    m.displayName(), m.uiApi(), m.layoutSemantics(), m.requires(), provider ? m.hostApis() : list,
                    provider ? list : m.providers(), m.unknown())));
            });
    }

    // ── style sheets ────────────────────────────────────────────────────────

    /** Creates an in-archive sheet {@code id} and attaches it last (highest precedence). */
    public static UiCommand addStyleSheet(String id) {
        return UiCommand.of("Add style sheet " + id, ctx -> {
            if (!OmuiFormat.PART_ID.matcher(id).matches()) {
                throw new UiCommandException("'" + id + "' is not a valid sheet id (lowercase, digits, _ - /)");
            }
            if (ctx.doc().styles().containsKey(id)) {
                throw new UiCommandException("A sheet named '" + id + "' already exists");
            }
            ctx.setDoc(ctx.doc().withStyle(new UiStyleSheet(id, Map.of(), List.of(), List.of(), Map.of())));
            attach(ctx, id, true);
        });
    }

    /** Attaches ({@code on}) or detaches a sheet reference (in-archive id or dependency id). */
    public static UiCommand attachStyleSheet(String id, boolean on) {
        return UiCommand.of((on ? "Attach " : "Detach ") + id, ctx -> attach(ctx, id, on));
    }

    private static void attach(UiEditContext ctx, String id, boolean on) {
        UiDocument d = ctx.doc().document();
        List<String> sheets = new ArrayList<>(d.styleSheets());
        sheets.remove(id);
        if (on) {
            sheets.add(id);
        }
        ctx.setDocument(new UiDocument(d.root(), sheets, d.codeBehind(), d.component(), d.unknown()));
    }

    /** Moves an attached sheet by {@code delta} in the precedence list. */
    public static UiCommand moveStyleSheet(String id, int delta) {
        return UiCommand.of("Reorder style sheets", ctx -> {
            UiDocument d = ctx.doc().document();
            List<String> sheets = new ArrayList<>(d.styleSheets());
            int i = sheets.indexOf(id);
            int to = Math.max(0, Math.min(sheets.size() - 1, i + delta));
            if (i < 0 || to == i) {
                return;
            }
            sheets.remove(i);
            sheets.add(to, id);
            ctx.setDocument(new UiDocument(d.root(), sheets, d.codeBehind(), d.component(), d.unknown()));
        });
    }

    /** Appends a rule; {@code selector} is validated. */
    public static UiCommand addRule(String sheetId, String selector, Map<String, UiValue> style) {
        return editSheet(sheetId, "Add rule " + selector, null, s -> {
            requireSelector(s, selector);
            List<StyleRule> rules = new ArrayList<>(s.rules());
            rules.add(new StyleRule(selector, style, List.of(), Map.of()));
            return withRules(s, rules);
        });
    }

    public static UiCommand removeRule(String sheetId, int index) {
        return editSheet(sheetId, "Delete rule", null, s -> {
            List<StyleRule> rules = new ArrayList<>(s.rules());
            requireIndex(rules, index);
            rules.remove(index);
            return withRules(s, rules);
        });
    }

    /** Moves rule {@code index} by {@code delta} (later rules win on equal specificity). */
    public static UiCommand moveRule(String sheetId, int index, int delta) {
        return editSheet(sheetId, "Reorder rules", null, s -> {
            List<StyleRule> rules = new ArrayList<>(s.rules());
            requireIndex(rules, index);
            int to = Math.max(0, Math.min(rules.size() - 1, index + delta));
            rules.add(to, rules.remove(index));
            return withRules(s, rules);
        });
    }

    public static UiCommand setRuleSelector(String sheetId, int index, String selector) {
        return editSheet(sheetId, "Edit selector", null, s -> {
            requireSelector(s, selector);
            List<StyleRule> rules = new ArrayList<>(s.rules());
            requireIndex(rules, index);
            StyleRule r = rules.get(index);
            rules.set(index, new StyleRule(selector, r.style(), r.transitions(), r.unknown()));
            return withRules(s, rules);
        });
    }

    /** Sets ({@code null} removes) one declaration of a rule. */
    public static UiCommand setRuleDeclaration(String sheetId, int index, String property, UiValue value) {
        return editSheet(sheetId, (value == null ? "Remove " : "Set ") + property,
            "rule:" + sheetId + ":" + index + ":" + property, s -> {
                List<StyleRule> rules = new ArrayList<>(s.rules());
                requireIndex(rules, index);
                StyleRule r = rules.get(index);
                rules.set(index, new StyleRule(r.selector(), Nodes.put(r.style(), property, value), r.transitions(),
                    r.unknown()));
                return withRules(s, rules);
            });
    }

    /**
     * Sets ({@code null} removes) the transition rule {@code index} declares for {@code property}
     * (#295). Typing and dragging in one field merge into one undo step.
     */
    public static UiCommand setRuleTransition(String sheetId, int index, String property,
                                              UiStyleSheet.StyleTransition transition) {
        return editSheet(sheetId, (transition == null ? "Remove " : "Set ") + property + " transition",
            "transition:" + sheetId + ":" + index + ":" + property, s -> {
                if (transition != null && (!(transition.duration() >= 0) || !(transition.delay() >= 0)
                    || transition.bezier() != null && transition.bezier().problem() != null)) {
                    throw new UiCommandException("A transition needs a duration and delay of 0 s or more"
                        + (transition.bezier() != null && transition.bezier().problem() != null
                        ? " and " + transition.bezier().problem() : ""));
                }
                List<StyleRule> rules = new ArrayList<>(s.rules());
                requireIndex(rules, index);
                StyleRule r = rules.get(index);
                List<UiStyleSheet.StyleTransition> ts = new ArrayList<>(r.transitions());
                ts.removeIf(t -> t.property().equals(property));
                if (transition != null) {
                    ts.add(transition);
                }
                rules.set(index, new StyleRule(r.selector(), r.style(), ts, r.unknown()));
                return withRules(s, rules);
            });
    }

    /** Sets ({@code null} removes) a {@code --token} of a sheet. */
    public static UiCommand setVariable(String sheetId, String name, UiValue value) {
        return editSheet(sheetId, (value == null ? "Remove " : "Set ") + name, "var:" + sheetId + ":" + name,
            s -> new UiStyleSheet(s.id(), Nodes.put(s.variables(), name, value), s.customStates(), s.rules(),
                s.unknown()));
    }

    private static UiCommand editSheet(String sheetId, String label, String mergeKey, SheetEdit fn) {
        return UiCommand.of(label, mergeKey, ctx -> {
            UiStyleSheet s = ctx.doc().styles().get(sheetId);
            if (s == null) {
                throw new UiCommandException("Style sheet '" + sheetId + "' is not part of this document"
                    + " (shared sheets are edited in their own file)");
            }
            ctx.setDoc(ctx.doc().withStyle(fn.apply(s)));
        });
    }

    @FunctionalInterface
    private interface SheetEdit {
        UiStyleSheet apply(UiStyleSheet s) throws UiCommandException;
    }

    private static UiStyleSheet withRules(UiStyleSheet s, List<StyleRule> rules) {
        return new UiStyleSheet(s.id(), s.variables(), s.customStates(), rules, s.unknown());
    }

    private static void requireSelector(UiStyleSheet s, String selector) throws UiCommandException {
        String problem = UiSelectors.problem(selector, new HashSet<>(s.customStates()));
        if (problem != null) {
            throw new UiCommandException("Selector: " + problem);
        }
    }

    private static void requireIndex(List<?> list, int index) throws UiCommandException {
        if (index < 0 || index >= list.size()) {
            throw new UiCommandException("No rule #" + index);
        }
    }

    // ── code-behind and scripts ─────────────────────────────────────────────

    /** Sets the document's code-behind module (in-archive script id or dependency id; null clears). */
    public static UiCommand setCodeBehind(String moduleId) {
        return UiCommand.of(moduleId == null ? "Remove code-behind" : "Set code-behind " + moduleId, ctx -> {
            UiDocument d = ctx.doc().document();
            ctx.setDocument(new UiDocument(d.root(), d.styleSheets(), moduleId, d.component(), d.unknown()));
        });
    }

    /** Creates or replaces an in-archive Lua module ({@code scripts/<id>.lua}). */
    public static UiCommand setScript(String id, String source) {
        return UiCommand.of("Edit script " + id, "script:" + id, ctx -> {
            if (!OmuiFormat.PART_ID.matcher(id).matches()) {
                throw new UiCommandException("'" + id + "' is not a valid script id");
            }
            ctx.setDoc(ctx.doc().withScript(id, source));
        });
    }

    /** A new in-archive module that becomes the code-behind. */
    public static UiCommand createCodeBehind(String id, String source) {
        return UiCommand.compound("Add code-behind " + id, List.of(setScript(id, source), setCodeBehind(id)));
    }

    // ── graphs and clips ────────────────────────────────────────────────────

    /** As {@link #replaceGraphs(OmuiArchive, OmuiArchive)} with no merge base (the copy owns everything it holds). */
    public static UiCommand replaceGraphs(OmuiArchive edited) {
        return replaceGraphs(edited, null);
    }

    /**
     * Takes the graph editor's work from an edited copy of the document, as one undo step: its
     * graphs and their editor layout entries, and the Lua modules / code-behind it changed ("Convert
     * to script"). It is a three-way merge against {@code base}, the state the copy started from:
     * only what the copy changed relative to {@code base} is taken, so edits made meanwhile
     * elsewhere (the Script panel, an agent's {@code set_script}, another graph op) survive. When
     * both sides changed the same Lua module or the code-behind, the save is refused naming it,
     * instead of silently reverting either side. {@code base == null} takes the copy's graphs,
     * scripts and code-behind as they are.
     */
    public static UiCommand replaceGraphs(OmuiArchive edited, OmuiArchive base) {
        return UiCommand.of("Edit behavior graphs", ctx -> {
            OmuiArchive d = ctx.doc();
            Map<String, UiBytes> editor = new LinkedHashMap<>();
            d.editor().forEach((k, v) -> {
                if (!k.startsWith(OmuiFormat.EDITOR_DIR + "graphs/")) {
                    editor.put(k, v);
                }
            });
            edited.editor().forEach((k, v) -> {
                if (k.startsWith(OmuiFormat.EDITOR_DIR + "graphs/")) {
                    editor.put(k, v);
                }
            });
            Map<String, com.openmason.engine.format.omui.UiGraph> graphs = base == null ? new LinkedHashMap<>(edited.graphs())
                : merge(base.graphs(), d.graphs(), edited.graphs(), null);
            List<String> conflicts = new ArrayList<>();
            Map<String, String> scripts = base == null ? withAll(d.scripts(), edited.scripts())
                : merge(base.scripts(), d.scripts(), edited.scripts(), conflicts);
            UiDocument doc = d.document();
            UiDocument ed = edited.document();
            String codeBehind;
            if (base == null) {
                codeBehind = ed.codeBehind() != null ? ed.codeBehind() : doc.codeBehind();
            } else {
                String was = base.document().codeBehind();
                boolean ours = !java.util.Objects.equals(was, ed.codeBehind());
                boolean theirs = !java.util.Objects.equals(was, doc.codeBehind());
                if (ours && theirs && !java.util.Objects.equals(ed.codeBehind(), doc.codeBehind())) {
                    conflicts.add("code-behind");
                }
                codeBehind = ours ? ed.codeBehind() : doc.codeBehind();
            }
            if (!conflicts.isEmpty()) {
                throw new UiCommandException("Not saved: " + String.join(", ", conflicts) + " changed both here and"
                    + " in the document since the graph editor opened it; apply or undo the other change, then save"
                    + " again (the graph edits are kept)");
            }
            UiDocument merged = new UiDocument(doc.root(), doc.styleSheets(), codeBehind, doc.component(), doc.unknown());
            ctx.setDoc(new OmuiArchive(d.manifest(), merged, d.styles(), graphs, d.animations(),
                d.stateMachines(), scripts,
                d.dependencies(), d.assets(), editor, d.extraEntries()));
        });
    }

    private static <V> Map<String, V> withAll(Map<String, V> a, Map<String, V> b) {
        Map<String, V> out = new LinkedHashMap<>(a);
        out.putAll(b);
        return out;
    }

    /**
     * Three-way merge of id-keyed parts: {@code theirs} (the document now) plus every id {@code ours}
     * changed, added or removed relative to {@code base}. With {@code conflicts}, ids both sides
     * changed differently are reported there (and ours is taken); without, ours wins.
     */
    static <V> Map<String, V> merge(Map<String, V> base, Map<String, V> theirs, Map<String, V> ours,
                                    List<String> conflicts) {
        Map<String, V> out = new LinkedHashMap<>(theirs);
        java.util.Set<String> ids = new java.util.LinkedHashSet<>(base.keySet());
        ids.addAll(ours.keySet());
        for (String id : ids) {
            V b = base.get(id);
            V o = ours.get(id);
            if (java.util.Objects.equals(b, o)) {
                continue; // we did not touch it: theirs stands
            }
            V t = theirs.get(id);
            if (conflicts != null && !java.util.Objects.equals(b, t) && !java.util.Objects.equals(o, t)) {
                conflicts.add(id);
            }
            if (o == null) {
                out.remove(id);
            } else {
                out.put(id, o);
            }
        }
        return out;
    }

    public static UiCommand putClip(UiAnimationClip clip) {
        return UiCommand.of("Edit animation " + clip.id(), "clip:" + clip.id(),
            ctx -> ctx.setDoc(ctx.doc().withAnimation(clip)));
    }

    public static UiCommand removeClip(String id) {
        return UiCommand.of("Delete animation " + id, ctx -> {
            OmuiArchive d = ctx.doc();
            Map<String, UiAnimationClip> clips = new LinkedHashMap<>(d.animations());
            if (clips.remove(id) == null) {
                throw new UiCommandException("No animation '" + id + "'");
            }
            ctx.setDoc(new OmuiArchive(d.manifest(), d.document(), d.styles(), d.graphs(), clips, d.stateMachines(), d.scripts(),
                d.dependencies(), d.assets(), d.editor(), d.extraEntries()));
        });
    }

    // ── dependencies and components ─────────────────────────────────────────

    /** Adds {@code row} unless a row with its id exists (existing rows are never replaced here). */
    public static UiCommand ensureDependency(UiDependency row) {
        return UiCommand.of("Add dependency " + row.id(), ctx -> ensure(ctx, row, null));
    }

    static void ensure(UiEditContext ctx, UiDependency row, UiBytes embeddedBytes) {
        OmuiArchive d = ctx.doc();
        if (d.dependencies().find(row.id()) != null) {
            return;
        }
        List<UiDependency> rows = new ArrayList<>(d.dependencies().entries());
        rows.add(row);
        d = d.withDependencies(new UiDependencies(rows, d.dependencies().unknown()));
        if (embeddedBytes != null && row.entry() != null && !d.assets().containsKey(row.entry())) {
            d = d.withAsset(row.entry(), embeddedBytes);
        }
        ctx.setDoc(d);
    }

    /**
     * Places an instance of component {@code componentId} at {@code at}, adding its shared
     * dependency row when the document does not list it yet. Parameters start at the
     * component's defaults (unset).
     */
    public static UiCommand addInstance(String componentId, UiDependency row, NodeLocation at) {
        return addInstance(componentId, row == null ? List.of() : List.of(row), at);
    }

    /**
     * As {@link #addInstance(String, UiDependency, NodeLocation)} with every row the component's
     * closure needs (nested components and their shared assets; see {@code ComponentDependencies}),
     * each added unless the document already lists it.
     */
    public static UiCommand addInstance(String componentId, List<UiDependency> rows, NodeLocation at) {
        return UiCommand.of("Add " + UiIds.stem(componentId), ctx -> {
            for (UiDependency row : rows) {
                ensure(ctx, row, null);
            }
            if (ctx.doc().dependencies().find(componentId) == null) {
                throw new UiCommandException("Component " + componentId + " is not a dependency of this document");
            }
            UiNode parent = ctx.require(at.parentId());
            NodeCommands.requireContainer(parent, at.slot());
            Set<String> ids = new HashSet<>(UiTree.ids(ctx.root()));
            UiNode node = Nodes.withInstance(Nodes.create(UiIds.fresh(UiIds.stem(componentId), ids),
                UiNode.INSTANCE_TYPE), new UiNode.ComponentInstance(componentId, Map.of(), List.of(), Map.of(), Map.of()));
            ctx.setRoot(UiTree.insert(ctx.root(), at, node));
            ctx.select(List.of(node.id()));
        });
    }

    /** Asset edits from the #285 layer (embed, extract, relink, rename) as one undoable step. */
    public static UiCommand assetEdit(com.openmason.engine.ui.assets.edit.AssetEdit edit) {
        return UiCommand.of(edit.label(), ctx -> {
            if (!edit.before().equals(ctx.doc())) {
                throw new UiCommandException(edit.label() + " was planned against an older version of the document");
            }
            ctx.applyAssetEdit(edit);
        });
    }
}
