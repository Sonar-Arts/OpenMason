package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.Wire;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.lang.ref.Reference;
import java.lang.ref.WeakReference;
import java.util.HashMap;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.CompletionStage;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicLong;

import static com.openmason.engine.ui.data.NativeData.ADDR;
import static com.openmason.engine.ui.data.NativeData.I64;

/**
 * The data and actions a game offers its UI documents (docs/ui-program/ui-data-binding.md). It is native (mason/ui_data.h):
 * bindings, scripts and graphs of every document that is open on it read the same values under the same rules. Java
 * registers roots and actions, and runs the handlers.
 *
 * <p>UI thread only, but for {@link DataCell#post}, {@link DataCollection#post} and {@link UiThreadQueue#post}.
 */
public final class UiHost {

    private static final Logger LOGGER = LoggerFactory.getLogger(UiHost.class);

    /** By the number native code knows a host by: a stub that held the host itself would keep it for good. */
    private static final Map<Long, WeakReference<UiHost>> HOSTS = new ConcurrentHashMap<>();
    private static final AtomicLong LAST_HOST = new AtomicLong();
    private static final Map<String, MemorySegment> OPERATIONS = new ConcurrentHashMap<>(); // names as C strings

    private static final class Upcall { // made with the first host
        static final MemorySegment ASK = stub();

        private static MemorySegment stub() {
            FunctionDescriptor ask = FunctionDescriptor.of(I64, ADDR, ADDR, ADDR, I64, ADDR);
            MethodType type = ask.toMethodType();
            try {
                return Linker.nativeLinker().upcallStub(MethodHandles.lookup().findStatic(UiHost.class, "ask", type), ask, Arena.global());
            } catch (ReflectiveOperationException e) {
                throw new IllegalStateException(e);
            }
        }
    }

    private final MemorySegment address;
    private final UiThreadQueue queue = new UiThreadQueue(this);
    private final DataRegistry data = new DataRegistry(this);
    private final ActionRegistry actions = new ActionRegistry(this);
    private final Map<Long, ActionContext> running = new HashMap<>();

    /** @throws IllegalStateException when the native library is missing or of another build */
    public UiHost() {
        NativeData.require();
        long number = LAST_HOST.incrementAndGet();
        HOSTS.put(number, new WeakReference<>(this));
        MemorySegment opened;
        try {
            opened = (MemorySegment) NativeData.OPEN.invokeExact(Upcall.ASK, MemorySegment.ofAddress(number));
        } catch (Throwable t) {
            throw NativeData.rethrow(t);
        }
        address = NativeData.own(this, opened, NativeData.CLOSE, () -> HOSTS.remove(number));
    }

    public DataRegistry data() {
        return data;
    }

    public ActionRegistry actions() {
        return actions;
    }

    public UiThreadQueue queue() {
        return queue;
    }

    /** Runs posted work: tasks, data from other threads, results of actions. Once a frame on the UI thread. */
    public int drain() {
        queue.drains();
        try {
            return (int) NativeData.down(() -> (int) NativeData.DRAIN.invokeExact(address));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** Declares a contract that something other than data roots and actions implements. */
    public void offer(HostContract contract) {
        call("offer", UiValue.of(contract.id()), UiValue.of(contract.version()));
    }

    /** A namespaced widget/draw provider ({@code stonebreak:CrucibleView}) at {@code version}. */
    public void offerProvider(String id, int version) {
        call("provider", UiValue.of(id), UiValue.of(version));
    }

    /**
     * This host as data: the contracts and providers it offers, and the schema of every root and action. Saved as JSON it
     * tells an editor without the game what documents run against.
     */
    public UiValue describe() {
        return call("describe");
    }

    /**
     * World leave, disconnect or session change: cancels every pending action of every document. What they still deliver
     * is stale.
     */
    public void advanceEpoch(String reason) {
        call("advance_epoch", UiValue.of(Objects.requireNonNullElse(reason, "")));
    }

    /** What native code finds this host by, for as long as somebody holds it: {@code mui_call "bind_host"}. */
    public long address() {
        return address.address();
    }

    UiValue call(String operation, UiValue... args) {
        MemorySegment name = OPERATIONS.computeIfAbsent(operation, o -> Arena.global().allocateFrom(o));
        try {
            return NativeData.ask(Wire.array(args),
                (in, length, out) -> (long) NativeData.CALL.invokeExact(address, name, in, length, out));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    void postTask(long task) {
        try {
            NativeData.down(() -> (int) NativeData.POST_TASK.invokeExact(address, task));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    // ── what the native host asks ───────────────────────────────────────────

    @SuppressWarnings("unused") // the upcall
    private static long ask(MemorySegment number, MemorySegment question, MemorySegment about, long length, MemorySegment out) {
        String q = question.reinterpret(Long.MAX_VALUE).getString(0);
        try {
            UiHost host = HOSTS.get(number.address()).get();
            return host == null ? 0 : NativeData.answer(host.answer(q, ValueCodec.decode(about, length)), out);
        } catch (RuntimeException e) {
            LOGGER.error("UI host question '{}' failed", q, e);
        } catch (Error e) {
            NativeCalls.failed(e);
        }
        return 0;
    }

    private UiValue answer(String question, UiValue about) {
        switch (question) {
            case "run" -> queue.run((long) Wire.number(about));
            case "start" -> {
                return start(about);
            }
            case "cancel" -> {
                ActionContext context = running.get((long) Wire.number(about));
                return context == null ? null : Wire.texts(context.cancel());
            }
            case "validate" -> {
                String problem = data.root(Wire.text(Wire.get(about, "root"))).edit().validator().problem(
                    new DataPath(Wire.text(Wire.get(about, "path"))), Wire.get(about, "value"), Wire.get(about, "draft"));
                return problem == null ? null : UiValue.of(problem);
            }
            case "thread" -> {
                return UiValue.of(Thread.currentThread().getName());
            }
            case "log" -> {
                String line = Wire.text(Wire.item(about, 1));
                if ("ERROR".equals(Wire.text(Wire.item(about, 0)))) {
                    LOGGER.error(line);
                } else {
                    LOGGER.warn(line);
                }
            }
            default -> throw new IllegalArgumentException("unknown question");
        }
        return null;
    }

    private UiValue start(UiValue about) {
        long call = (long) Wire.number(Wire.get(about, "call"));
        ActionContext context = new ActionContext();
        running.put(call, context);
        CompletionStage<UiValue> stage;
        try {
            stage = actions.handler(Wire.text(Wire.get(about, "action")))
                .handle(Wire.get(about, "args") instanceof UiValue.Obj o ? o : UiValue.Obj.EMPTY, context);
        } catch (RuntimeException e) {
            running.remove(call);
            return failure("threw", e);
        }
        if (stage == null || stage instanceof CompletableFuture<UiValue> f && f.isDone()) {
            running.remove(call);
            return stage == null ? ok(null) : outcome((CompletableFuture<UiValue>) stage);
        }
        stage.whenComplete((v, t) -> queue.post(() -> {
            running.remove(call);
            call("complete", UiValue.of(call), t == null ? ok(v) : failure("failed", unwrap(t)));
        }));
        return null;
    }

    private static UiValue outcome(CompletableFuture<UiValue> done) {
        try {
            return ok(done.join());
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
}
