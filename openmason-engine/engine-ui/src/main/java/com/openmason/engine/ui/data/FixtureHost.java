package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiManifest;
import com.openmason.engine.format.omui.UiRequirements;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.io.CanonicalJson;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CompletableFuture;
import java.util.stream.Collectors;

/**
 * The editor's stand-in host (#289): deterministic data and action responses from a fixture,
 * with no game services behind it. It offers every contract the document declares, so the
 * preview runs what the game would, and records each call so tests and the editor can inspect
 * them. Async work only advances when {@link #release} is called or the queue is drained.
 *
 * <p>Fixture JSON (every member optional):
 * <pre>{@code
 * {
 *   "data":        { "session": { "online": true } },
 *   "collections": { "slots": { "identity": "id", "items": [ { "id": 1 } ] } },
 *   "contracts":   { "session": "stonebreak:session" },          // root -> contract id
 *   "editable":    { "settings": { "commit": "stonebreak:settings.apply" } },
 *   "actions": {
 *     "stonebreak:network.resync": { "params": { "full": "bool" }, "result": { "chunks": 12 } },
 *     "stonebreak:world.load":     { "pending": true },          // held until release()
 *     "stonebreak:world.delete":   { "error": "permission denied" }
 *   }
 * }
 * }</pre>
 * Any other top-level member is shorthand for a {@code data} root, so the format's in-archive
 * {@code editor/fixtures.json} ({@code {"session": {"online": true}}}) is a fixture as it is.
 * Reading it is native (native/ui_author/src/contracts.hpp). Data types are inferred from the fixture values. A root
 * without a {@code contracts} entry belongs to the declared contract it names: the one whose local id (after the namespace) is the
 * root or ends in {@code .<root>} ({@code session} → {@code stonebreak:session}, {@code vitals} →
 * {@code stonebreak:player.vitals}); with no such contract it belongs to {@code fixture:<root>},
 * which no document declares, so the document cannot observe it (#327) — name the contract in
 * {@code contracts}. An action without {@code contract} belongs to the longest declared contract
 * id it extends ({@code stonebreak:session.leave} → {@code stonebreak:session}).
 */
public final class FixtureHost {

    /** One recorded invocation. */
    public record Call(String actionId, UiValue.Obj args, CallSite site) {
    }

    private final UiHost host = new UiHost();
    private final List<Call> calls = new ArrayList<>();
    private final Map<String, Deque<CompletableFuture<UiValue>>> held = new HashMap<>();
    private final UiValue fixture;
    private final Map<String, List<UiManifest.HostRequirement>> declared;

    /** A fixture as it was read; the types are {@link DataType#wire}. */
    private record Content(List<Root> roots, List<Action> actions) {
    }

    /** @param commit the action that applies edits; null: read-only */
    private record Root(String name, String contract, int version, UiValue type, UiValue value, String commit,
                        boolean collection) {
    }

    /** @param commits the root whose edits it applies; null: it only answers */
    private record Action(String id, String contract, int version, UiValue params, UiValue result,
                          ActionSpec.Reentrancy reentrancy, boolean cancellable, UiValue answer, String error,
                          boolean pending, String commits) {
    }

    /** @throws IllegalArgumentException with everything that is wrong with it */
    private FixtureHost(UiValue fixture, UiRequirements needs) {
        this.fixture = fixture;
        declared = Map.of("hostApis", needs == null ? List.of() : needs.hostApis());
        if (needs != null) {
            needs.hostApis().forEach(h -> host.offer(HostContract.of(h.id(), h.version())));
            needs.providers().forEach(p -> host.offerProvider(p.id(), p.version()));
        }
        UiDiagnostics d = new UiDiagnostics();
        Content c = NativeAuthor.find(Content.class, d, "fixture_read", fixture, declared);
        if (d.hasErrors()) {
            throw new IllegalArgumentException(d.list().stream().map(UiDiagnostic::message)
                .collect(Collectors.joining("; ")));
        }
        c.roots().forEach(this::register);
        c.actions().forEach(this::register);
    }

    /** The archive's own {@code editor/fixtures.json} (#284), or no data when it has none. */
    public static final String ARCHIVE_ENTRY = "editor/fixtures.json";

    public static FixtureHost forArchive(OmuiArchive doc) {
        UiBytes bytes = doc.editor().get(ARCHIVE_ENTRY);
        return bytes == null ? empty(doc.manifest()) : parse(bytes.toArray(), ARCHIVE_ENTRY, doc.manifest());
    }

    public static FixtureHost empty(UiRequirements declared) {
        return of(UiValue.Obj.EMPTY, declared);
    }

    /** Parses fixture JSON; malformed JSON is an {@link IllegalArgumentException} naming {@code entry}. */
    public static FixtureHost parse(byte[] json, String entry, UiRequirements declared) {
        UiDiagnostics d = new UiDiagnostics();
        UiValue v = CanonicalJson.parse(json, entry, d);
        if (v == null) {
            throw new IllegalArgumentException("fixture " + entry + ": " + d.list());
        }
        return of(v, declared);
    }

    public static FixtureHost of(UiValue fixture, UiRequirements declared) {
        return new FixtureHost(fixture, declared);
    }

    public UiHost host() {
        return host;
    }

    /** Every call so far, in order. */
    public List<Call> calls() {
        return List.copyOf(calls);
    }

    /** The cell of a fixture data root, to drive notifications from a test or editor control. */
    public DataCell cell(String root) {
        DataRoot r = host.data().root(root);
        return r != null && r.source() instanceof DataCell c ? c : null;
    }

    public DataCollection collection(String root) {
        DataRoot r = host.data().root(root);
        return r != null && r.source() instanceof DataCollection c ? c : null;
    }

    /** Completes the oldest held call of {@code actionId}; the result reaches the UI at the next drain. */
    public boolean release(String actionId, UiValue result) {
        CompletableFuture<UiValue> f = next(actionId);
        return f != null && f.complete(result);
    }

    public boolean releaseFailure(String actionId, String message) {
        CompletableFuture<UiValue> f = next(actionId);
        return f != null && f.completeExceptionally(new IllegalStateException(message));
    }

    public int heldCount(String actionId) {
        Deque<CompletableFuture<UiValue>> q = held.get(actionId);
        return q == null ? 0 : q.size();
    }

    private CompletableFuture<UiValue> next(String actionId) {
        Deque<CompletableFuture<UiValue>> q = held.get(actionId);
        return q == null ? null : q.pollFirst();
    }

    // ── loading ─────────────────────────────────────────────────────────────

    private void register(Root r) {
        HostContract contract = HostContract.of(r.contract(), r.version());
        DataType type = DataType.read(r.type());
        if (r.collection()) {
            DataCollection col = new DataCollection((DataType.ListOf) type);
            col.setAll(((UiValue.Arr) r.value()).items());
            host.data().register(r.name(), col, contract);
        } else if (r.commit() == null) {
            host.data().register(r.name(), new DataCell(type, r.value()), contract);
        } else {
            host.data().registerEditable(r.name(), new DataCell(type, r.value()), contract,
                new EditPolicy(r.commit(), null));
        }
    }

    private void register(Action a) {
        ActionSpec spec = new ActionSpec(a.id(), HostContract.of(a.contract(), a.version()), 1,
            (DataType.Obj) DataType.read(a.params()), DataType.read(a.result()), a.reentrancy(), a.cancellable());
        host.actions().register(spec, (args, ctx) -> {
            calls.add(new Call(a.id(), args, ctx.site()));
            if (a.commits() != null) {
                cell(a.commits()).set(args.get("value"));
            }
            if (a.error() != null) {
                return CompletableFuture.failedFuture(new IllegalStateException(a.error()));
            }
            if (!a.pending()) {
                return CompletableFuture.completedFuture(a.answer());
            }
            CompletableFuture<UiValue> future = new CompletableFuture<>();
            held.computeIfAbsent(a.id(), k -> new ArrayDeque<>()).addLast(future);
            ctx.onCancel(() -> held.get(a.id()).remove(future));
            return future;
        });
    }

    // ── drift against the real host ─────────────────────────────────────────

    /**
     * Where this fixture disagrees with {@code reference}, the host the document really runs
     * against (the game's): data roots or actions the reference does not have, a root under a
     * different contract, fixture values or results the reference's schema would reject, and
     * action parameters it does not declare (or declares with another type). A fixture may leave
     * fields out (a preview shows a subset), but everything it does say must be true of the real
     * host, so a preview never works with data the game can never produce.
     *
     * @return problems, empty when the fixture is a faithful stand-in
     */
    public List<String> compatibility(UiHost reference) {
        return NativeAuthor.ask(WireTypes.TEXTS, "fixture_compatibility", fixture, declared, reference.describe());
    }
}
