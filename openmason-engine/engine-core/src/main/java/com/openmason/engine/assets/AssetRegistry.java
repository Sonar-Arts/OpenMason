package com.openmason.engine.assets;

import com.openmason.engine.cenda.CendaKernels;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.locks.ReentrantReadWriteLock;
import java.util.function.Consumer;

/**
 * Loads assets by id, shares them, and reloads them when their files change: the FFM binding of the engine's native
 * asset registry ({@code mason/assets.h}, {@code mas_*}, OpenMason #133). The native side decides what is loaded, by
 * whom and in which order, counts references, tracks dependencies and watches files; this class holds the Java values
 * and calls the host's loaders.
 *
 * <pre>{@code
 * AssetRegistry assets = new AssetRegistry(source, 2);
 * AssetType<Model> models = assets.type("model", load -> Model.read(load.read(load.id())));
 * Asset<Model> cow = assets.acquire(models, "/models/cow.omo");   // loads in the background
 * cow.get();                                                      // waits for it
 * assets.watch(sourceTree, "/", 250);                             // development builds: hot reload
 * assets.update(budgetNanos);                                     // every frame, on the owner thread
 * }</pre>
 *
 * <p><b>Threads.</b> The thread that calls {@link #update} first owns the registry: finish steps, reload listeners and
 * disposal run there, and reloads land there, all at once. Everything else may be called from any thread.
 *
 * <p>No Java fallback: without the native library the constructor throws {@link IllegalStateException}.
 */
public final class AssetRegistry implements AutoCloseable {

    private static final Logger LOGGER = LoggerFactory.getLogger(AssetRegistry.class);

    /** Must equal {@code MAS_ABI_VERSION} in assets.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    static final int ERR_CLOSED = -4;
    static final int TYPE_FINISH = 1;
    static final int STATE_LOADED = 2, STATE_READY = 3, STATE_FAILED = 4;
    static final int USE_CURRENT = 0, USE_STAGED = 1, RUN_JOB = 2, NO_VALUE = 3;
    static final int EVENT_NONE = 0, EVENT_READY = 1, EVENT_FAILED = 2, EVENT_FINISH = 3, EVENT_COMMIT = 4,
        EVENT_RELOADED = 5, EVENT_RETIRE = 6, EVENT_DISPOSE = 7;

    /** What happened to a file ({@link #changed}). */
    public enum Change { MODIFIED, CREATED, DELETED }

    /** Hears of a reloaded asset on the owner thread, when every asset of the round has its new value. */
    @FunctionalInterface
    public interface ReloadListener<T> {
        /** @param old the value before, still intact during this call; null when it had none (it had failed) */
        void reloaded(String id, T old, T now);
    }

    /** Counters for debug displays. {@code reloads} = rounds landed, {@code reloaded} = assets they replaced. */
    public record Stats(int assets, int ready, int failed, int loading, int watchedFiles, long reloads,
                        long reloaded) {
    }

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;
    private static final long JOB_BYTES = 16, EVENT_BYTES = 24, STATS_BYTES = 40;

    private static final String FAILURE;
    private static final MethodHandle LAST_ERROR, CREATE, SHUTDOWN, DESTROY, TYPE_ADD, ACQUIRE, RELEASE, STATE, WAIT,
        ERROR, JOB_NEXT, CLAIM, JOB_FILE, JOB_LIST, JOB_DEPEND, JOB_RESOLVE, JOB_END, NEXT_EVENT, FINISH_END, WATCH,
        CHANGED, RELOAD, GET_STATS;

    static {
        String failure = null;
        SymbolLookup lookup = null;
        try {
            Path lib = CendaKernels.libraryPath().orElse(null);
            if (lib == null) {
                failure = "Open Mason native library not found (searched -Dcenda.kernels.path, CENDA_KERNELS_PATH, the "
                    + "build folders and the copy packaged in engine-core); build it with openmason-engine/cenda/build-kernels.sh";
            } else {
                lookup = SymbolLookup.libraryLookup(lib, Arena.global());
                int have = (int) Linker.nativeLinker().downcallHandle(
                    lookup.find("mas_abi_version").orElseThrow(
                        () -> new IllegalStateException("library has no asset registry (mas_abi_version missing)")),
                    FunctionDescriptor.of(I32)).invokeExact();
                if (have != EXPECTED_ABI) {
                    failure = "Mason asset registry at " + lib + " has ABI " + have + " (expected " + EXPECTED_ABI
                        + "); rebuild with openmason-engine/cenda/build-kernels.sh";
                    lookup = null;
                }
            }
        } catch (Throwable t) {
            failure = "Mason asset registry failed to load: " + t;
            lookup = null;
        }
        FAILURE = failure;
        LAST_ERROR = handle(lookup, "mas_last_error", FunctionDescriptor.of(ADDR));
        CREATE = handle(lookup, "mas_create", FunctionDescriptor.of(ADDR));
        SHUTDOWN = handle(lookup, "mas_shutdown", FunctionDescriptor.ofVoid(ADDR));
        DESTROY = handle(lookup, "mas_destroy", FunctionDescriptor.ofVoid(ADDR));
        TYPE_ADD = handle(lookup, "mas_type_add", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        ACQUIRE = handle(lookup, "mas_acquire", FunctionDescriptor.of(I64, ADDR, I32, ADDR));
        RELEASE = handle(lookup, "mas_release", FunctionDescriptor.of(I32, ADDR, I64));
        STATE = handle(lookup, "mas_state", FunctionDescriptor.of(I32, ADDR, I64));
        WAIT = handle(lookup, "mas_wait", FunctionDescriptor.of(I32, ADDR, I64, I32));
        ERROR = handle(lookup, "mas_error", FunctionDescriptor.of(I32, ADDR, I64, ADDR, I32));
        JOB_NEXT = handle(lookup, "mas_job_next", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
        CLAIM = handle(lookup, "mas_claim", FunctionDescriptor.of(I32, ADDR, I64, ADDR));
        JOB_FILE = handle(lookup, "mas_job_file", FunctionDescriptor.of(I32, ADDR, I64, ADDR));
        JOB_LIST = handle(lookup, "mas_job_list", FunctionDescriptor.of(I32, ADDR, I64, ADDR, ADDR));
        JOB_DEPEND = handle(lookup, "mas_job_depend", FunctionDescriptor.of(I64, ADDR, I64, I32, ADDR));
        JOB_RESOLVE = handle(lookup, "mas_job_resolve", FunctionDescriptor.of(I32, ADDR, I64, I64, ADDR));
        JOB_END = handle(lookup, "mas_job_end", FunctionDescriptor.of(I32, ADDR, I64, ADDR));
        NEXT_EVENT = handle(lookup, "mas_next_event", FunctionDescriptor.of(I32, ADDR, ADDR));
        FINISH_END = handle(lookup, "mas_finish_end", FunctionDescriptor.of(I32, ADDR, I64, ADDR));
        WATCH = handle(lookup, "mas_watch", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32));
        CHANGED = handle(lookup, "mas_changed", FunctionDescriptor.of(I32, ADDR, ADDR, I32));
        RELOAD = handle(lookup, "mas_reload", FunctionDescriptor.of(I32, ADDR, I64));
        GET_STATS = handle(lookup, "mas_get_stats", FunctionDescriptor.of(I32, ADDR, ADDR));
        if (FAILURE != null) LOGGER.error(FAILURE);
    }

    private static MethodHandle handle(SymbolLookup lookup, String name, FunctionDescriptor fd) {
        if (lookup == null) return null;
        return lookup.find(name).map(symbol -> Linker.nativeLinker().downcallHandle(symbol, fd))
            .orElseThrow(() -> new IllegalStateException("asset registry symbol missing: " + name));
    }

    /** One asset's Java side. {@code value} is set before the native side calls it ready. */
    static final class Entry {
        final long number;
        final AssetType<Object> type;
        final String id;
        volatile Object value;
        /** What the last reload produced, until it lands. */
        volatile Object staged;
        volatile boolean ready;
        volatile Throwable failure;
        /** The value the last landing replaced, until it is retired. */
        Object old;

        Entry(long number, AssetType<Object> type, String id) {
            this.number = number;
            this.type = type;
            this.id = id;
        }

        Object newest() {
            Object s = staged;
            return s != null ? s : value;
        }

        @Override
        public String toString() {
            return type.name + " '" + id + "'";
        }
    }

    private final AssetSource source;
    private final MemorySegment ptr;
    /** Held for reading by every native call, so that {@link #close} frees nothing in use. */
    private final ReentrantReadWriteLock lifetime = new ReentrantReadWriteLock();
    private volatile boolean closed;

    private final List<AssetType<?>> types = new CopyOnWriteArrayList<>();
    private final Map<Long, Entry> entries = new ConcurrentHashMap<>();
    private final Map<AssetType<?>, List<ReloadListener<Object>>> listeners = new ConcurrentHashMap<>();
    private final List<Thread> workers = new ArrayList<>();
    /** The load this thread is inside of. */
    private final ThreadLocal<Entry> loading = new ThreadLocal<>();
    private volatile Thread owner;
    private boolean updating;

    /**
     * @param source  where files are read
     * @param workers threads that load in the background; 0 = everything loads in {@link Asset#get} and {@link #update}
     * @throws IllegalStateException when the native library is unavailable
     */
    public AssetRegistry(AssetSource source, int workers) {
        this.source = Objects.requireNonNull(source, "source");
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
        try {
            ptr = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw rethrow(t);
        }
        if (ptr.equals(MemorySegment.NULL)) throw new IllegalStateException("mas_create: " + lastError());
        for (int i = 0; i < workers; i++) {
            Thread t = new Thread(this::work, "asset-loader-" + (i + 1));
            t.setDaemon(true);
            t.start();
            this.workers.add(t);
        }
    }

    /** True when the native registry loaded and passed its handshake. */
    public static boolean isAvailable() {
        return FAILURE == null;
    }

    /** Why the registry is unavailable, or null when it is available. */
    public static String unavailableReason() {
        return FAILURE;
    }

    AssetSource source() {
        return source;
    }

    // ── types and assets ────────────────────────────────────────────────────

    /** A type of asset without a finish step, whose values are left to the garbage collector. */
    public <T> AssetType<T> type(String name, AssetType.Loader<T> loader) {
        return type(name, loader, null, null);
    }

    /**
     * Registers a type of asset.
     *
     * @param name     unique in this registry
     * @param finisher the step on the owner thread, or null
     * @param disposer given every value that was unloaded, replaced or not completed, on the owner thread; or null
     */
    public <T> AssetType<T> type(String name, AssetType.Loader<T> loader, AssetType.Finisher<T> finisher,
                                 Consumer<T> disposer) {
        Objects.requireNonNull(loader, "loader");
        int number = (int) call(a -> (int) TYPE_ADD.invokeExact(ptr, a.allocateFrom(name),
            finisher != null ? TYPE_FINISH : 0));
        AssetType<T> type = new AssetType<>(this, number, name, loader, finisher, disposer);
        types.add(type);
        return type;
    }

    /** A reference to asset {@code id}, which begins to load in the background if it is new. Close it when done. */
    public <T> Asset<T> acquire(AssetType<T> type, String id) {
        return new Asset<>(this, entry(type, id, a -> (long) ACQUIRE.invokeExact(ptr, type.number, a.allocateFrom(id))));
    }

    /** Runs {@code listener} for every asset of {@code type} that was reloaded; listeners run in the order added. */
    @SuppressWarnings("unchecked")
    public <T> void onReload(AssetType<T> type, ReloadListener<T> listener) {
        listeners.computeIfAbsent(own(type), t -> new CopyOnWriteArrayList<>()).add((ReloadListener<Object>) listener);
    }

    private AssetType<?> own(AssetType<?> type) {
        if (type.registry != this) throw new IllegalArgumentException("asset type " + type + " is of another registry");
        return type;
    }

    /** The entry of the asset {@code nativeCall} returns; under one lock, so a worker never sees one without. */
    @SuppressWarnings("unchecked")
    private Entry entry(AssetType<?> type, String id, Call nativeCall) {
        own(type);
        synchronized (entries) {
            long number = call(nativeCall);
            return entries.computeIfAbsent(number, n -> new Entry(n, (AssetType<Object>) type, id));
        }
    }

    private Entry entry(long number) {
        Entry e = entries.get(number);
        if (e != null) return e;
        synchronized (entries) { // its creator is between the native call and the map
            return entries.get(number);
        }
    }

    boolean isReady(Entry e) {
        if (e.ready) return true;
        if (state(e) != STATE_READY) return false;
        e.ready = true;
        return true;
    }

    private int state(Entry e) {
        return (int) call(a -> (int) STATE.invokeExact(ptr, e.number));
    }

    Object await(Entry e) {
        while (!isReady(e)) {
            if (loading.get() != null) {
                throw new IllegalStateException("while loading " + loading.get() + ", require " + e
                    + " from the load instead of waiting for it: the two could wait for each other");
            }
            if (claim(e)) continue;
            int state = (int) call(a -> (int) WAIT.invokeExact(ptr, e.number, -1));
            if (state == STATE_FAILED) {
                throw new IllegalStateException(e + " failed to load: " + error(e), e.failure);
            }
            if (state == STATE_LOADED) awaitOwner(e);
        }
        return e.value;
    }

    /** {@code e} waits for the owner thread: be it, or let it work. */
    private void awaitOwner(Entry e) {
        if (owner == null) owner = Thread.currentThread();
        if (Thread.currentThread() != owner) {
            java.util.concurrent.locks.LockSupport.parkNanos(1_000_000L);
        } else if (updating) {
            throw new IllegalStateException(e + " needs its finish step, which cannot run inside another one or a "
                + "reload listener");
        } else {
            update(Long.MAX_VALUE);
        }
    }

    String error(Entry e) {
        return withArena(a -> {
            int length = (int) check((int) ERROR.invokeExact(ptr, e.number, MemorySegment.NULL, 0));
            if (length == 0) return null;
            MemorySegment text = a.allocate(length + 1L);
            check((int) ERROR.invokeExact(ptr, e.number, text, length + 1));
            return text.getString(0);
        });
    }

    void reload(Entry e) {
        call(a -> (int) RELOAD.invokeExact(ptr, e.number));
    }

    void release(Entry e) {
        if (!closed) call(a -> (int) RELEASE.invokeExact(ptr, e.number));
    }

    // ── loading ─────────────────────────────────────────────────────────────

    private void work() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment job = arena.allocate(JOB_BYTES, 8);
            while (nextJob(job, -1)) run(entry(job.get(I64, 0)));
        }
    }

    /** False when none came or the registry closes. */
    private boolean nextJob(MemorySegment job, int timeoutMillis) {
        lifetime.readLock().lock();
        try {
            if (closed) return false;
            int got = (int) JOB_NEXT.invokeExact(ptr, timeoutMillis, job);
            return got != ERR_CLOSED && check(got) == 1;
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.readLock().unlock();
        }
    }

    /** Loads {@code e} on this thread if its load has not begun. */
    private boolean claim(Entry e) {
        boolean mine = call(a -> (int) CLAIM.invokeExact(ptr, e.number, a.allocate(JOB_BYTES, 8))) == 1;
        if (mine) run(e);
        return mine;
    }

    private void run(Entry e) {
        Entry outer = loading.get();
        loading.set(e);
        String error = null;
        try {
            Object value = e.type.loader.load(new AssetLoad(this, e));
            if (value == null) throw new IllegalStateException("its loader returned null");
            e.failure = null;
            if (e.value == null) {
                e.value = value; // the first one counts from the end of the job on
            } else {
                e.staged = value;
            }
        } catch (Throwable t) { // also linkage errors: a worker must outlive a broken loader
            e.failure = t;
            error = message(t);
            LOGGER.error("Asset {} did not load{}: {}", e, e.value != null ? "; the previous version stays" : "", error);
            LOGGER.debug("Asset {}", e, t);
        } finally {
            if (outer == null) {
                loading.remove();
            } else {
                loading.set(outer);
            }
        }
        String reason = error;
        try {
            call(a -> (int) JOB_END.invokeExact(ptr, e.number, text(a, reason)));
        } catch (IllegalStateException ex) {
            if (!closed) throw ex; // closed while it loaded: nobody waits for it
        }
    }

    private static String message(Throwable t) {
        return t.getMessage() != null && !t.getMessage().isBlank() ? t.getMessage() : t.toString();
    }

    void dependOnFile(Entry e, String path) {
        call(a -> (int) JOB_FILE.invokeExact(ptr, e.number, a.allocateFrom(path)));
    }

    void dependOnListing(Entry e, String folder, String suffix) {
        call(a -> (int) JOB_LIST.invokeExact(ptr, e.number, a.allocateFrom(folder), a.allocateFrom(suffix)));
    }

    Entry depend(Entry e, AssetType<?> type, String id) {
        return entry(type, id, a -> (long) JOB_DEPEND.invokeExact(ptr, e.number, type.number, a.allocateFrom(id)));
    }

    @SuppressWarnings("unchecked")
    <D> D require(Entry e, AssetType<D> type, String id) throws AssetException {
        Entry dep;
        try {
            dep = depend(e, type, id);
        } catch (IllegalStateException refused) { // a cycle
            throw new AssetException(refused.getMessage(), refused);
        }
        while (true) {
            int use = (int) call(a -> (int) JOB_RESOLVE.invokeExact(ptr, e.number, dep.number,
                a.allocate(JOB_BYTES, 8)));
            switch (use) {
                case RUN_JOB -> run(dep);
                case USE_CURRENT -> {
                    return (D) dep.value;
                }
                case USE_STAGED -> {
                    return (D) dep.newest();
                }
                default -> throw new AssetException(dep + " failed to load: " + error(dep), dep.failure);
            }
        }
    }

    // ── the owner thread ────────────────────────────────────────────────────

    /**
     * Runs finish steps, lands reloads and unloads what nobody holds, until nothing is left or {@code budgetNanos}
     * passed. Call it every frame from one thread. A reload lands completely even if that takes longer.
     */
    public void update(long budgetNanos) {
        if (owner == null) owner = Thread.currentThread();
        if (Thread.currentThread() != owner) {
            throw new IllegalStateException("the asset registry belongs to thread " + owner.getName());
        }
        if (updating) throw new IllegalStateException("update called from inside an update");
        updating = true;
        long start = System.nanoTime();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment event = arena.allocate(EVENT_BYTES, 8);
            boolean more = false;
            while (more || System.nanoTime() - start < budgetNanos) {
                int kind = (int) call(a -> (int) NEXT_EVENT.invokeExact(ptr, event));
                if (kind == EVENT_NONE) {
                    if (workers.isEmpty() && nextJob(event, 0)) {
                        run(entry(event.get(I64, 0)));
                        continue;
                    }
                    return;
                }
                more = event.get(I32, 20) != 0;
                handle(kind, entry(event.get(I64, 8)));
            }
        } finally {
            updating = false;
        }
    }

    private void handle(int kind, Entry e) {
        switch (kind) {
            case EVENT_READY -> e.ready = true;
            case EVENT_FINISH -> finish(e);
            case EVENT_FAILED -> {
                Object dropped = e.staged;
                e.staged = null;
                if (state(e) == STATE_FAILED) { // it had no value before either
                    dropped = e.value;
                    e.value = null;
                }
                dispose(e, dropped);
            }
            case EVENT_COMMIT -> {
                if (e.staged != null) {
                    e.old = e.value;
                    e.value = e.staged;
                    e.staged = null;
                }
                e.ready = true;
            }
            case EVENT_RELOADED -> {
                LOGGER.info("Reloaded {}", e);
                for (ReloadListener<Object> l : listeners.getOrDefault(e.type, List.of())) {
                    try {
                        l.reloaded(e.id, e.old, e.value);
                    } catch (RuntimeException | LinkageError ex) {
                        LOGGER.error("A listener failed on the reload of {}", e, ex);
                    }
                }
            }
            case EVENT_RETIRE -> {
                Object old = e.old;
                e.old = null;
                dispose(e, old);
            }
            case EVENT_DISPOSE -> {
                entries.remove(e.number);
                dispose(e, e.value);
            }
            default -> throw new IllegalStateException("unknown asset event " + kind);
        }
    }

    private void finish(Entry e) {
        String error = null;
        try {
            e.type.finisher.finish(e.id, e.newest());
        } catch (Exception | LinkageError ex) {
            e.failure = ex;
            error = message(ex);
            LOGGER.error("Asset {} could not be finished", e, ex);
        }
        String reason = error;
        call(a -> (int) FINISH_END.invokeExact(ptr, e.number, text(a, reason)));
    }

    private static void dispose(Entry e, Object value) {
        if (value == null || e.type.disposer == null) return;
        try {
            e.type.disposer.accept(value);
        } catch (RuntimeException | LinkageError ex) {
            LOGGER.error("Disposing of {} failed", e, ex);
        }
    }

    // ── changes ─────────────────────────────────────────────────────────────

    /**
     * Hot reload for development builds: watches every file under {@code folder} and reloads the assets made from one
     * that changed, and those that depend on them, in the next {@link #update}s. A file counts once it stopped
     * changing for {@code intervalMillis}.
     *
     * @param prefix what comes before a file's path in the folder in the paths assets are read by ({@code "/"})
     * @throws IllegalStateException when the folder does not exist
     */
    public void watch(Path folder, String prefix, int intervalMillis) {
        call(a -> (int) WATCH.invokeExact(ptr, a.allocateFrom(folder.toAbsolutePath().toString()),
            a.allocateFrom(prefix), intervalMillis));
    }

    /** Reports a changed file from another source than {@link #watch}; returns how many assets will reload. */
    public int changed(String path, Change change) {
        return (int) call(a -> (int) CHANGED.invokeExact(ptr, a.allocateFrom(path), change.ordinal()));
    }

    public Stats stats() {
        return withArena(a -> {
            MemorySegment s = a.allocate(STATS_BYTES, 8);
            check((int) GET_STATS.invokeExact(ptr, s));
            return new Stats(s.get(I32, 0), s.get(I32, 4), s.get(I32, 8), s.get(I32, 12), s.get(I32, 16),
                s.get(I64, 24), s.get(I64, 32));
        });
    }

    /** Stops the workers and the watcher and disposes of every value. Call it on the owner thread. */
    @Override
    public void close() {
        if (closed) return;
        try {
            SHUTDOWN.invokeExact(ptr);
            for (Thread w : workers) w.join();
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            LOGGER.warn("Interrupted while closing; the asset registry's memory is not freed");
            closed = true;
            return;
        } catch (Throwable t) {
            throw rethrow(t);
        }
        lifetime.writeLock().lock();
        try {
            if (closed) return;
            closed = true;
            DESTROY.invokeExact(ptr);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.writeLock().unlock();
        }
        for (Entry e : entries.values()) {
            dispose(e, e.staged);
            dispose(e, e.value);
        }
        entries.clear();
    }

    // ── calls ───────────────────────────────────────────────────────────────

    @FunctionalInterface
    private interface Call {
        long run(Arena arena) throws Throwable;
    }

    @FunctionalInterface
    private interface Read<R> {
        R run(Arena arena) throws Throwable;
    }

    private long call(Call call) {
        return withArena(a -> check(call.run(a)));
    }

    private <R> R withArena(Read<R> body) {
        lifetime.readLock().lock();
        try (Arena arena = Arena.ofConfined()) {
            if (closed) throw new IllegalStateException("the asset registry is closed");
            return body.run(arena);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.readLock().unlock();
        }
    }

    private static MemorySegment text(Arena arena, String text) {
        return text == null ? MemorySegment.NULL : arena.allocateFrom(text);
    }

    private static long check(long code) {
        if (code < 0) throw new IllegalStateException(lastError());
        return code;
    }

    private static String lastError() {
        try {
            return ((MemorySegment) LAST_ERROR.invokeExact()).reinterpret(Long.MAX_VALUE).getString(0);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException e) return e;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
