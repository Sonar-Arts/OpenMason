package com.openmason.engine.assets;

import com.openmason.engine.abi.AssetsAbi;
import com.openmason.engine.abi.AssetsAbi.mas_event;
import com.openmason.engine.abi.AssetsAbi.mas_job;
import com.openmason.engine.abi.AssetsAbi.mas_stats;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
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

    static final int ERR_CLOSED = AssetsAbi.MAS_ERR_CLOSED;
    static final int TYPE_FINISH = AssetsAbi.MAS_TYPE_FINISH;
    static final int STATE_LOADED = AssetsAbi.MAS_STATE_LOADED, STATE_READY = AssetsAbi.MAS_STATE_READY,
        STATE_FAILED = AssetsAbi.MAS_STATE_FAILED;
    static final int USE_CURRENT = AssetsAbi.MAS_USE_CURRENT, USE_STAGED = AssetsAbi.MAS_USE_STAGED,
        RUN_JOB = AssetsAbi.MAS_RUN_JOB, NO_VALUE = AssetsAbi.MAS_NO_VALUE;
    static final int EVENT_NONE = AssetsAbi.MAS_EVENT_NONE, EVENT_READY = AssetsAbi.MAS_EVENT_READY,
        EVENT_FAILED = AssetsAbi.MAS_EVENT_FAILED, EVENT_FINISH = AssetsAbi.MAS_EVENT_FINISH,
        EVENT_COMMIT = AssetsAbi.MAS_EVENT_COMMIT, EVENT_RELOADED = AssetsAbi.MAS_EVENT_RELOADED,
        EVENT_RETIRE = AssetsAbi.MAS_EVENT_RETIRE, EVENT_DISPOSE = AssetsAbi.MAS_EVENT_DISPOSE;

    /** What happened to a file ({@link #changed}). */
    public enum Change { MODIFIED, CREATED, DELETED }

    /** Hears of a reloaded asset on the owner thread, when every asset of the round has its new value. */
    @FunctionalInterface
    public interface ReloadListener<T> {
        /** @param old the value before, still intact during this call; null when it had none (it had failed) */
        void reloaded(String id, T old, T now);
    }

    /**
     * A host in C++ that shares this registry ({@code mason/host/assets.hpp}, "Two hosts, one registry"): it has types and
     * values of its own, which assets of either side may depend on and which are reloaded together. This side runs the loop and
     * hands over what is about the other's types.
     */
    public interface OtherHost {
        /** Load the asset of this {@code mas_job}, on this thread. */
        void run(MemorySegment job);

        /** Do what this {@code mas_event} asks for, on the owner thread. */
        void handle(MemorySegment event);

        /** The registry ends: nothing loads any more, and it is freed right after this. The last chance to give back its assets. */
        default void close() {
        }
    }

    /**
     * An asset of the {@link OtherHost} that a load requires ({@link AssetLoad#require(int, String)}).
     *
     * @param staged whether the load is to use the value it was just loaded with, which has not landed yet
     */
    public record Required(long asset, boolean staged) {
    }

    /** Counters for debug displays. {@code reloads} = rounds landed, {@code reloaded} = assets they replaced. */
    public record Stats(int assets, int ready, int failed, int loading, int watchedFiles, long reloads,
                        long reloaded) {
    }

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final long JOB_BYTES = mas_job.BYTES, EVENT_BYTES = mas_event.BYTES, STATS_BYTES = mas_stats.BYTES;

    private static final String FAILURE = AssetsAbi.API.failure();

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
    private volatile OtherHost other;
    private boolean updating;

    /**
     * @param source  where files are read
     * @param workers threads that load in the background; 0 = everything loads in {@link Asset#get} and {@link #update}
     * @throws IllegalStateException when the native library is unavailable
     */
    public AssetRegistry(AssetSource source, int workers) {
        this.source = Objects.requireNonNull(source, "source");
        if (FAILURE != null) throw new IllegalStateException(FAILURE);
        ptr = AssetsAbi.mas_create();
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

    // ── another host ────────────────────────────────────────────────────────

    /** The native registry ({@code mas_registry*}), for a host in C++ to share, until its {@link OtherHost#close}. */
    public MemorySegment handle() {
        return ptr;
    }

    /** From now on {@code host} gets what is about its types. Before the first of its assets is asked for. */
    public void share(OtherHost host) {
        if (other != null) throw new IllegalStateException("the asset registry has another host already");
        other = Objects.requireNonNull(host, "host");
    }

    /** Loads the asset of a {@code mas_job} on this thread, if its type is one of this side's: the other host asks when it needs it. */
    public boolean run(MemorySegment job) {
        MemorySegment j = job.reinterpret(JOB_BYTES);
        Entry e = entry(mas_job.get_asset(j), mas_job.get_type(j));
        if (e == null) return false;
        run(e);
        return true;
    }

    /** Runs a job this thread took, whoever's it is. */
    private void pass(MemorySegment job) {
        if (run(job)) return;
        OtherHost host = other;
        if (host != null) {
            host.run(job);
        } else {
            long asset = mas_job.get_asset(job);
            call(a -> AssetsAbi.mas_job_end(ptr, asset, text(a, "no host of the registry has this type of asset")));
        }
    }

    Required require(Entry e, int type, String id) throws AssetException {
        long dep;
        try {
            dep = call(a -> AssetsAbi.mas_job_depend(ptr, e.number, type, a.allocateFrom(id)));
        } catch (IllegalStateException refused) { // a cycle
            throw new AssetException(refused.getMessage(), refused);
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment job = arena.allocate(JOB_BYTES, 8);
            while (true) {
                int use = (int) call(a -> AssetsAbi.mas_job_resolve(ptr, e.number, dep, job));
                if (use == USE_CURRENT || use == USE_STAGED) return new Required(dep, use == USE_STAGED);
                if (use != RUN_JOB) throw new AssetException("'" + id + "' failed to load: " + error(dep), null);
                pass(job);
            }
        }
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
        int number = (int) call(a -> AssetsAbi.mas_type_add(ptr, a.allocateFrom(name),
            finisher != null ? TYPE_FINISH : 0));
        AssetType<T> type = new AssetType<>(this, number, name, loader, finisher, disposer);
        types.add(type);
        return type;
    }

    /** A reference to asset {@code id}, which begins to load in the background if it is new. Close it when done. */
    public <T> Asset<T> acquire(AssetType<T> type, String id) {
        return new Asset<>(this, entry(type, id, a -> AssetsAbi.mas_acquire(ptr, type.number, a.allocateFrom(id))));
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

    /** The entry of an asset by number, which may be new here: another host asked for it. Null when its type is another host's. */
    @SuppressWarnings("unchecked")
    private Entry entry(long number, int type) {
        Entry e = entries.get(number);
        if (e != null) return e;
        synchronized (entries) { // its creator is between the native call and the map
            e = entries.get(number);
            if (e != null) return e;
            for (AssetType<?> t : types) {
                if (t.number != type) continue;
                String id = text((to, capacity) -> AssetsAbi.mas_id(ptr, number, to, capacity));
                Entry made = new Entry(number, (AssetType<Object>) t, id == null ? "" : id);
                entries.put(number, made);
                return made;
            }
            return null;
        }
    }

    boolean isReady(Entry e) {
        if (e.ready) return true;
        if (state(e) != STATE_READY) return false;
        e.ready = true;
        return true;
    }

    private int state(Entry e) {
        return (int) call(a -> AssetsAbi.mas_state(ptr, e.number));
    }

    Object await(Entry e) {
        while (!isReady(e)) {
            if (loading.get() != null) {
                throw new IllegalStateException("while loading " + loading.get() + ", require " + e
                    + " from the load instead of waiting for it: the two could wait for each other");
            }
            if (claim(e)) continue;
            int state = (int) call(a -> AssetsAbi.mas_wait(ptr, e.number, -1));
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
        return error(e.number);
    }

    private String error(long asset) {
        return text((to, capacity) -> AssetsAbi.mas_error(ptr, asset, to, capacity));
    }

    @FunctionalInterface
    private interface TextCall {
        int run(MemorySegment to, int capacity);
    }

    /** What the call writes; null when that is nothing. */
    private String text(TextCall call) {
        return withArena(a -> {
            int length = (int) check(call.run(MemorySegment.NULL, 0));
            if (length == 0) return null;
            MemorySegment text = a.allocate(length + 1L);
            check(call.run(text, length + 1));
            return text.getString(0);
        });
    }

    void reload(Entry e) {
        call(a -> AssetsAbi.mas_reload(ptr, e.number));
    }

    void release(Entry e) {
        if (!closed) call(a -> AssetsAbi.mas_release(ptr, e.number));
    }

    // ── loading ─────────────────────────────────────────────────────────────

    private void work() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment job = arena.allocate(JOB_BYTES, 8);
            while (nextJob(job, -1)) pass(job);
        }
    }

    /** False when none came or the registry closes. */
    private boolean nextJob(MemorySegment job, int timeoutMillis) {
        lifetime.readLock().lock();
        try {
            if (closed) return false;
            int got = AssetsAbi.mas_job_next(ptr, timeoutMillis, job);
            return got != ERR_CLOSED && check(got) == 1;
        } finally {
            lifetime.readLock().unlock();
        }
    }

    /** Loads {@code e} on this thread if its load has not begun. */
    private boolean claim(Entry e) {
        boolean mine = call(a -> AssetsAbi.mas_claim(ptr, e.number, a.allocate(JOB_BYTES, 8))) == 1;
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
            call(a -> AssetsAbi.mas_job_end(ptr, e.number, text(a, reason)));
        } catch (IllegalStateException ex) {
            if (!closed) throw ex; // closed while it loaded: nobody waits for it
        }
    }

    private static String message(Throwable t) {
        return t.getMessage() != null && !t.getMessage().isBlank() ? t.getMessage() : t.toString();
    }

    void dependOnFile(Entry e, String path) {
        call(a -> AssetsAbi.mas_job_file(ptr, e.number, a.allocateFrom(path)));
    }

    void dependOnListing(Entry e, String folder, String suffix) {
        call(a -> AssetsAbi.mas_job_list(ptr, e.number, a.allocateFrom(folder), a.allocateFrom(suffix)));
    }

    Entry depend(Entry e, AssetType<?> type, String id) {
        return entry(type, id, a -> AssetsAbi.mas_job_depend(ptr, e.number, type.number, a.allocateFrom(id)));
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
            int use = (int) call(a -> AssetsAbi.mas_job_resolve(ptr, e.number, dep.number,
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
                int kind = (int) call(a -> AssetsAbi.mas_next_event(ptr, event));
                if (kind == EVENT_NONE) {
                    if (workers.isEmpty() && nextJob(event, 0)) {
                        pass(event); // as large as a job
                        continue;
                    }
                    return;
                }
                more = mas_event.get_more(event) != 0;
                Entry e = entry(mas_event.get_asset(event), mas_event.get_type(event));
                if (e != null) {
                    handle(kind, e);
                } else if (other != null) {
                    other.handle(event);
                }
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
        call(a -> AssetsAbi.mas_finish_end(ptr, e.number, text(a, reason)));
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
        call(a -> AssetsAbi.mas_watch(ptr, a.allocateFrom(folder.toAbsolutePath().toString()),
            a.allocateFrom(prefix), intervalMillis));
    }

    /** Reports a changed file from another source than {@link #watch}; returns how many assets will reload. */
    public int changed(String path, Change change) {
        return (int) call(a -> AssetsAbi.mas_changed(ptr, a.allocateFrom(path), change.ordinal()));
    }

    public Stats stats() {
        return withArena(a -> {
            MemorySegment s = a.allocate(STATS_BYTES, 8);
            check(AssetsAbi.mas_get_stats(ptr, s));
            return new Stats(mas_stats.get_assets(s), mas_stats.get_ready(s), mas_stats.get_failed(s), mas_stats.get_loading(s), mas_stats.get_watched(s),
                mas_stats.get_reloads(s), mas_stats.get_reloaded(s));
        });
    }

    /** Stops the workers and the watcher and disposes of every value. Call it on the owner thread. */
    @Override
    public void close() {
        if (closed) return;
        try {
            AssetsAbi.mas_shutdown(ptr);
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
            if (other != null) other.close();
            closed = true;
            AssetsAbi.mas_destroy(ptr);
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
        long run(Arena arena);
    }

    @FunctionalInterface
    private interface Read<R> {
        R run(Arena arena);
    }

    private long call(Call call) {
        return withArena(a -> check(call.run(a)));
    }

    private <R> R withArena(Read<R> body) {
        lifetime.readLock().lock();
        try (Arena arena = Arena.ofConfined()) {
            if (closed) throw new IllegalStateException("the asset registry is closed");
            return body.run(arena);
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
        return (AssetsAbi.mas_last_error()).reinterpret(Long.MAX_VALUE).getString(0);
    }

    private static RuntimeException rethrow(Throwable t) {
        if (t instanceof RuntimeException e) return e;
        if (t instanceof Error e) throw e;
        return new IllegalStateException(t);
    }
}
