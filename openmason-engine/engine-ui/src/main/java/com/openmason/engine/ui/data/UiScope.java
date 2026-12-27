package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;
import com.openmason.engine.ui.runtime.binding.UiConverter;
import com.openmason.engine.ui.runtime.binding.UiConverters;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.CompletionStage;
import java.util.function.Consumer;

/**
 * Everything one open document holds on its host (docs/ui-program/ui-data-binding.md). The rules (contracts, drafts,
 * pending calls, watches) are native; this answers the native scope's questions from the host's roots and actions,
 * pushes what changes, and lets code read, edit and call like a binding or a script does.
 */
public final class UiScope implements AutoCloseable {

    private final UiHost host;
    private final UiDocumentInstance ui;
    private final boolean ownsDocument;
    private final Consumer<UiProblem> problems;
    private final Map<String, Subscription> observed = new HashMap<>();
    private final Map<Long, ActionContext> running = new HashMap<>();
    private final Map<Long, ActionCall> calls = new HashMap<>();
    private final Map<Long, DataListener> watches = new HashMap<>();
    private final EditSession edits = new EditSession(this);
    private long lastWatch;
    private int problemsSeen;
    private boolean closed;

    /**
     * @param declared contract id -> version the document declares; null: unchecked
     * @param problems hears what goes wrong; null: the document's diagnostics have it
     */
    UiScope(UiHost host, UiDocumentInstance ui, boolean ownsDocument, Map<String, Integer> declared,
            UiConverters converters, Consumer<UiProblem> problems) {
        this.host = host;
        this.ui = ui;
        this.ownsDocument = ownsDocument;
        this.problems = problems;
        ui.answer("root", name -> root(host.data().root(Wire.text(name))));
        ui.answer("action", id -> action(host.actions().spec(Wire.text(id))));
        ui.answer("state", v -> state(Wire.text(Wire.item(v, 0)), Wire.flag(Wire.item(v, 1))));
        ui.answer("unobserve", name -> {
            observed.remove(Wire.text(name)).close();
            return null;
        });
        ui.answer("validate", this::validate);
        ui.answer("start", this::start);
        ui.answer("cancel", this::cancel);
        ui.answer("settled", this::settled);
        ui.answer("watched", v -> {
            watches.get((long) Wire.number(Wire.item(v, 0))).changed(DataState.read(Wire.item(v, 1)),
                Wire.list(Wire.item(v, 2), ListChange::read));
            return null;
        });
        ui.answer("converter", name -> {
            UiConverter c = converters.find(Wire.text(name));
            return c == null ? null : Wire.object("result", c.result().wire(), "back", UiValue.of(c.back() != null));
        });
        ui.answer("convert", v -> convert(converters, Wire.items(v)));
        Map<String, UiValue> contracts = new HashMap<>();
        if (declared != null) {
            declared.forEach((id, version) -> contracts.put(id, UiValue.of(version)));
        }
        host.opened(this);
        ui.call("bind", declared == null ? UiValue.NULL : new UiValue.Obj(contracts));
    }

    // ── what the native scope asks ──────────────────────────────────────────

    private static UiValue root(DataRoot r) {
        return r == null ? null : Wire.object("contract", UiValue.of(r.contract().id()), "type", r.source().type().wire(),
            "commit", r.edit() == null ? null : UiValue.of(r.edit().commitAction()));
    }

    private static UiValue action(ActionSpec s) {
        return s == null ? null : Wire.object("contract", UiValue.of(s.contract().id()), "since", UiValue.of(s.since()),
            "params", s.params().wire(), "result", s.result().wire(), "reentrancy", UiValue.of(switch (s.reentrancy()) {
                case REJECT_WHILE_PENDING -> "reject";
                case CANCEL_PREVIOUS -> "cancel";
                case PARALLEL -> "parallel";
            }), "cancellable", UiValue.of(s.cancellable()));
    }

    private UiValue state(String name, boolean observe) {
        DataSource source = host.data().root(name).source();
        if (observe) {
            observed.put(name, source.subscribe((state, changes) -> {
                boolean edits = !changes.isEmpty() && !changes.contains(ListChange.RESET);
                call("data_changed", Wire.array(Wire.object("root", UiValue.of(name), edits ? "changes" : "state",
                    edits ? new UiValue.Arr(changes.stream().map(ListChange::wire).toList()) : state.wire())));
            }));
        }
        return source.state().wire();
    }

    private UiValue validate(UiValue edit) {
        String problem = host.data().root(Wire.text(Wire.get(edit, "root"))).edit().validator().problem(
            DataPath.parse(Wire.text(Wire.get(edit, "path"))), Wire.get(edit, "value"), Wire.get(edit, "draft"));
        return problem == null ? null : UiValue.of(problem);
    }

    private UiValue start(UiValue call) {
        long token = (long) Wire.number(Wire.get(call, "token"));
        UiValue args = Wire.get(call, "args");
        ActionContext context = new ActionContext(site(Wire.text(Wire.get(call, "element")),
            CallSite.Origin.valueOf(Wire.text(Wire.get(call, "origin")).toUpperCase(java.util.Locale.ROOT))),
            (long) Wire.number(Wire.get(call, "generation")));
        CompletionStage<UiValue> stage;
        running.put(token, context);
        try {
            stage = host.actions().entry(Wire.text(Wire.get(call, "action"))).handler()
                .handle(args instanceof UiValue.Obj o ? o : UiValue.Obj.EMPTY, context);
        } catch (RuntimeException e) {
            running.remove(token);
            return failure("threw", e);
        }
        if (stage == null) {
            running.remove(token);
            return Wire.object("ok", UiValue.NULL);
        }
        if (stage instanceof CompletableFuture<UiValue> f && f.isDone()) {
            running.remove(token);
            return outcome(f);
        }
        stage.whenComplete((v, t) -> host.queue().post(() -> {
            running.remove(token);
            if (!ui.isClosed()) { // a late completion of a call that was cancelled is reported as stale
                call("complete", UiValue.of(token), t == null ? ok(v) : failure("failed", unwrap(t)));
            }
        }));
        return null;
    }

    private static UiValue outcome(CompletableFuture<UiValue> f) {
        try {
            return ok(f.join());
        } catch (CompletionException | CancellationException e) {
            return failure("failed", unwrap(e));
        }
    }

    private static UiValue ok(UiValue v) {
        return Wire.object("ok", Wire.orNull(v));
    }

    private static UiValue failure(String how, Throwable t) {
        return Wire.object(how, UiValue.of(t.toString()), "message", UiValue.of(String.valueOf(t.getMessage())));
    }

    private static Throwable unwrap(Throwable t) {
        return t instanceof CompletionException && t.getCause() != null ? t.getCause() : t;
    }

    private UiValue cancel(UiValue token) {
        ActionContext context = running.get((long) Wire.number(token));
        return context == null ? null : Wire.texts(context.cancel().stream().map(RuntimeException::toString).toList());
    }

    private static UiValue convert(UiConverters converters, List<UiValue> v) {
        UiConverter c = converters.find(Wire.text(v.get(0)));
        try {
            UiValue out = (Wire.flag(v.get(1)) ? c.back() : c.to()).apply(v.get(2));
            return out == null ? UiValue.Obj.EMPTY : Wire.object("value", out);
        } catch (RuntimeException e) {
            return Wire.object("failed", UiValue.of(e.toString()));
        }
    }

    void epochAdvanced(String reason) {
        call("advance_epoch", UiValue.of(reason));
    }

    // ── for code ────────────────────────────────────────────────────────────

    /** The native scope's operation; what it reported since the last one goes to {@code problems}. */
    UiValue call(String op, UiValue... args) {
        UiValue v = ui.call(op, args);
        if (problems != null) {
            ui.diagnostics().stream().skip(problemsSeen).peek(d -> problemsSeen++).toList()
                .forEach(d -> UiProblem.of(d, documentId()).ifPresent(problems));
        }
        if (closed && ownsDocument && running.isEmpty()) {
            ui.close(); // nothing is owed any more
        }
        return v;
    }

    void callbackFailed(RuntimeException e) {
        call("report", UiValue.of("ERROR"), UiValue.of("ACTION_CALLBACK_FAILED"), UiValue.of(""),
            UiValue.of("callback: " + e));
    }

    public UiHost host() {
        return host;
    }

    public String documentId() {
        return ui.document().manifest().documentId();
    }

    public CallSite site(String elementKey, CallSite.Origin origin) {
        return new CallSite(documentId(), elementKey, origin);
    }

    /** Whether the document declares the contract of this root. */
    public boolean declares(String root) {
        return host.data().root(root) != null && Wire.text(call("undeclared", UiValue.of(root))).isEmpty();
    }

    public void requireDeclared(DataPath path, CallSite site) {
        checked(call("require_declared", UiValue.of(path.toString()), UiValue.of(site.elementKey()),
            UiValue.of(site.origin().name())), site, path.toString());
    }

    /** Edits in progress included. */
    public DataState read(DataPath path) {
        return DataState.read(call("read", UiValue.of(path.toString())));
    }

    /** Hears changes of the value, not the value it has now. */
    public Subscription watch(DataPath path, Consumer<DataState> listener) {
        Objects.requireNonNull(listener, "listener");
        return watchList(path, (state, changes) -> listener.accept(state));
    }

    /** The same with the edits that led there; none when the list was replaced. */
    public Subscription watchList(DataPath path, DataListener listener) {
        if (!declares(path.rootName())) {
            return Subscription.NONE;
        }
        long id = ++lastWatch;
        watches.put(id, Objects.requireNonNull(listener, "listener"));
        call("watch", UiValue.of(path.toString()), UiValue.of(id));
        return () -> {
            if (watches.remove(id) != null && !ui.isClosed()) {
                call("unwatch", UiValue.of(id));
            }
        };
    }

    public int subscriptionCount() {
        return ui.isClosed() ? 0 : Wire.whole(Wire.item(call("watch_count"), 0));
    }

    public EditSession edits() {
        return edits;
    }

    /** @throws UiActionException for a call that does not fit the contract */
    public ActionCall invoke(String action, UiValue.Obj args, CallSite site) {
        if (ui.isClosed()) {
            return ActionCall.rejected(this);
        }
        return actionCall(call("invoke", UiValue.of(action), args == null ? UiValue.Obj.EMPTY : args,
            UiValue.of(site.elementKey()), UiValue.of(site.origin().name())), site, action);
    }

    ActionCall actionCall(UiValue v, CallSite site, String action) {
        if (v instanceof UiValue.Null) {
            return null;
        }
        List<UiValue> call = Wire.items(checked(v, site, action));
        ActionCall c = new ActionCall(this, (long) Wire.number(call.get(0)));
        c.settle(call);
        if (c.isPending()) {
            calls.put(c.id(), c);
        }
        return c;
    }

    private static UiValue checked(UiValue v, CallSite site, String subject) {
        String code = Wire.text(Wire.get(v, "error"));
        if (code != null) {
            throw new UiActionException(UiActionException.Code.valueOf(code), site, subject,
                Wire.text(Wire.get(v, "message")));
        }
        return v;
    }

    private UiValue settled(UiValue v) {
        ActionCall c = calls.remove((long) Wire.number(Wire.item(v, 0)));
        if (c != null) {
            c.settle(Wire.items(v));
        }
        return null;
    }

    public boolean isPending(String action) {
        return !ui.isClosed() && Wire.list(call("pending_actions"), Wire::text).contains(action);
    }

    public long generation() {
        return (long) Wire.number(Wire.item(call("scope"), 0));
    }

    /** Pending calls are cancelled, and what they still deliver is stale. */
    public long renew(String reason) {
        call("renew", UiValue.of(reason));
        return generation();
    }

    public boolean isClosed() {
        return closed;
    }

    /** Releases what it holds on the host. A document closes its scope itself. */
    @Override
    public void close() {
        if (closed) {
            return;
        }
        closed = true;
        host.closed(this);
        if (ownsDocument) {
            call("close");
        }
        new ArrayList<>(observed.values()).forEach(Subscription::close);
        observed.clear();
        watches.clear();
    }
}
