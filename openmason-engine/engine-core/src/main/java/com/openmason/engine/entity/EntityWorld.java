package com.openmason.engine.entity;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;
import java.util.concurrent.locks.ReentrantReadWriteLock;

import static com.openmason.engine.entity.CendaEntities.BODY_BYTES;
import static com.openmason.engine.entity.CendaEntities.CLIP_BYTES;
import static com.openmason.engine.entity.CendaEntities.F32;
import static com.openmason.engine.entity.CendaEntities.F64;
import static com.openmason.engine.entity.CendaEntities.FILTER_BYTES;
import static com.openmason.engine.entity.CendaEntities.I32;
import static com.openmason.engine.entity.CendaEntities.I64;
import static com.openmason.engine.entity.CendaEntities.RAY_HIT_BYTES;
import static com.openmason.engine.entity.CendaEntities.TYPE_DESC_BYTES;
import static com.openmason.engine.entity.CendaEntities.rethrow;

/**
 * One native entity world ({@code ce_world}, OpenMason #114): handles, the deferred spawn/despawn
 * lifecycle, the live order, entity-type descriptors, bodies + spatial queries, hit boxes + ray
 * queries (OpenMason #139) and clip clocks.
 * The behaviour lives in C++ ({@code cenda/native/kernels/src/entity/}); this class only marshals.
 *
 * <p><b>Handles</b> are 64-bit, never 0; a handle kept after its entity left stops matching anything
 * (its slot's generation moved on). {@link #slotOf(long)} gives a small dense index a host can key
 * its own per-entity objects by.
 *
 * <p><b>Coordinates (OpenMason #142, CE ABI 2).</b> Positions are {@code double}s relative to the
 * world's frame origin ({@link #setOrigin}, default 0). The spatial index is a 3D grid of
 * {@code cellSize}-block cells keyed by absolute {@code long} cell triples, exact at any distance;
 * moving the origin shifts the stored bodies into the new frame.
 *
 * <p><b>Threads.</b> {@link #spawn} and {@link #despawn} may be called from any thread. Every other
 * method belongs to the world's owner thread (the one that commits). The query/output buffers are
 * reused per world, so results are valid until the owner's next call.
 *
 * <p><b>Lifetime.</b> {@link #close} frees the native world; owner calls after it throw, and an
 * off-thread spawn racing it returns 0. A world that is never closed is freed once unreachable.
 */
public final class EntityWorld implements AutoCloseable {

    /** {@code ce_state} values. */
    public static final int STATE_NONE = 0;
    public static final int STATE_PENDING = 1;
    public static final int STATE_LIVE = 2;
    public static final int STATE_REMOVING = 3;
    public static final int STATE_RETIRED = 4;

    /** Type ids are 0 .. MAX_TYPES-1. */
    public static final int MAX_TYPES = 4096;

    private static final int COUNT_LIVE = 0;
    private static final int COUNT_PENDING = 1;
    private static final int COUNT_REMOVING = 2;

    private static final int KIND_SPAWNS = 0;
    private static final int KIND_DESPAWNS = 1;
    private static final int KIND_BOX = 0;
    private static final int KIND_AABB = 1;

    private static final int HIT_MODEL = 1; // ce_body.hit_shape: model bounds (0 = the body box)
    private static final long HIT_FIELDS = 56; // offset of hit_shape; the rest follows it
    private static final long SCRATCH_BYTES = 128;

    /** {@link #modelHitBox}'s ce_body and, after it, the double[6] it answers with; per thread. */
    private static final ThreadLocal<MemorySegment> HIT_BOX_BODY =
        ThreadLocal.withInitial(() -> Arena.ofAuto().allocate(BODY_BYTES + 48, 8));

    private static final Cleaner CLEANER = Cleaner.create();

    private final ReentrantReadWriteLock lifetime = new ReentrantReadWriteLock();
    private final Cleaner.Cleanable cleanable;
    private volatile MemorySegment world;

    // Owner-thread scratch: grown on demand, freed with the world object.
    private final Arena arena = Arena.ofAuto();
    private MemorySegment handles;
    private MemorySegment bodies;
    private MemorySegment rayHits;
    private final MemorySegment ray; // double origin[3], direction[3]
    private final MemorySegment filter;
    private final MemorySegment scratch; // ce_type_desc / ce_body / ce_clip_state / double[6] / out distance
    private long originX, originY, originZ;

    private EntityWorld(MemorySegment world) {
        this.world = world;
        this.handles = arena.allocate(I64, 256);
        this.bodies = arena.allocate(BODY_BYTES * 64, 8);
        this.filter = arena.allocate(FILTER_BYTES, 8);
        this.rayHits = arena.allocate(RAY_HIT_BYTES * 32, 8);
        this.ray = arena.allocate(48, 8);
        this.scratch = arena.allocate(SCRATCH_BYTES, 8);
        this.cleanable = CLEANER.register(this, new Destroy(world));
    }

    /**
     * Creates a native world. {@code cellSize} is the 3D spatial grid's cell edge in blocks
     * (&lt;= 0 picks 8).
     *
     * @throws IllegalStateException when the Cenda entity model is unavailable (the message says why)
     */
    public static EntityWorld create(int cellSize) {
        if (!CendaEntities.isAvailable()) {
            throw new IllegalStateException("Cenda entity model unavailable: " + CendaEntities.unavailableReason());
        }
        try {
            MemorySegment w = (MemorySegment) CendaEntities.WORLD_CREATE.invokeExact(cellSize);
            if (w.equals(MemorySegment.NULL)) {
                throw new IllegalStateException("ce_world_create failed: " + CendaEntities.lastError());
            }
            return new EntityWorld(w);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The dense slot index a handle names (0-based); stable while the entity is in the world. */
    public static int slotOf(long handle) {
        return (int) (handle & 0xFFFFFFFFL) - 1;
    }

    private record Destroy(MemorySegment world) implements Runnable {
        @Override
        public void run() {
            try {
                CendaEntities.WORLD_DESTROY.invokeExact(world);
            } catch (Throwable ignored) {
                // nothing to do: the process is releasing the world
            }
        }
    }

    private MemorySegment w() {
        MemorySegment current = world;
        if (current == null) {
            throw new IllegalStateException("EntityWorld is closed");
        }
        return current;
    }

    @Override
    public void close() {
        lifetime.writeLock().lock();
        try {
            if (world != null) {
                world = null;
                cleanable.clean();
            }
        } finally {
            lifetime.writeLock().unlock();
        }
    }

    /**
     * Moves the frame origin (absolute cell). Stored bodies (pending ones too) shift by old - new so they
     * keep their absolute place; positions passed or returned afterwards are relative to the new origin.
     * Owner thread.
     */
    public void setOrigin(long ox, long oy, long oz) {
        try {
            int rc = (int) CendaEntities.SET_ORIGIN.invokeExact(w(), ox, oy, oz);
            if (rc != 0) {
                throw new IllegalStateException("ce_set_origin: " + CendaEntities.lastError());
            }
        } catch (Throwable t) {
            throw rethrow(t);
        }
        originX = ox;
        originY = oy;
        originZ = oz;
    }

    public long originX() {
        return originX;
    }

    public long originY() {
        return originY;
    }

    public long originZ() {
        return originZ;
    }

    public boolean isClosed() {
        return world == null;
    }

    // ---- types ---------------------------------------------------------------------------------

    public void defineType(int typeId, EntityTypeDesc desc) {
        try (Arena call = Arena.ofConfined()) {
            MemorySegment d = scratch;
            d.set(F32, 0, desc.width());
            d.set(F32, 4, desc.height());
            d.set(F32, 8, desc.length());
            d.set(F32, 12, desc.legHeight());
            d.set(I32, 16, desc.flags());
            MemorySegment model = desc.modelId() == null ? MemorySegment.NULL : call.allocateFrom(desc.modelId());
            int rc = (int) CendaEntities.TYPE_DEFINE.invokeExact(w(), typeId, d, model);
            if (rc != 0) {
                throw new IllegalArgumentException("ce_type_define(" + typeId + "): " + CendaEntities.lastError());
            }
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The type's descriptor, or null when it is not defined. */
    public EntityTypeDesc type(int typeId) {
        try {
            int ok = (int) CendaEntities.TYPE_GET.invokeExact(w(), typeId, scratch);
            if (ok == 0) {
                return null;
            }
            MemorySegment id = (MemorySegment) CendaEntities.TYPE_MODEL_ID.invokeExact(w(), typeId);
            String modelId = id.equals(MemorySegment.NULL) ? null : id.reinterpret(Integer.MAX_VALUE).getString(0);
            return new EntityTypeDesc(scratch.get(F32, 0), scratch.get(F32, 4), scratch.get(F32, 8),
                scratch.get(F32, 12), scratch.get(I32, 16), modelId);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    // ---- lifecycle -----------------------------------------------------------------------------

    /**
     * Queues an entity (any thread). Returns its handle (state PENDING until {@link #commitSpawns}),
     * or 0 when the type is undefined or the world is closed.
     */
    public long spawn(int typeId, int flags, double x, double y, double z, float yaw) {
        lifetime.readLock().lock();
        try {
            if (world == null) {
                return 0L;
            }
            return (long) CendaEntities.SPAWN.invokeExact(world, typeId, flags, x, y, z, yaw);
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.readLock().unlock();
        }
    }

    /**
     * Queues the entity's removal (any thread). True when it was pending (now cancelled) or live
     * (now removing); false when already removing/retired, stale, or the world is closed.
     */
    public boolean despawn(long handle) {
        lifetime.readLock().lock();
        try {
            if (world == null) {
                return false;
            }
            return (int) CendaEntities.DESPAWN.invokeExact(world, handle) == 1;
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.readLock().unlock();
        }
    }

    /** Brings every queued entity into the world, in queue order, into {@code out} (cleared first). */
    public void commitSpawns(HandleList out) {
        out.clear();
        drain(KIND_SPAWNS, out);
    }

    /** Takes every removing entity out of the world, in despawn order, into {@code out} (cleared first). */
    public void commitDespawns(HandleList out) {
        out.clear();
        drain(KIND_DESPAWNS, out);
    }

    private void drain(int kind, HandleList out) {
        int cap = (int) (handles.byteSize() / 8);
        try {
            while (true) {
                int n = kind == KIND_SPAWNS
                    ? (int) CendaEntities.COMMIT_SPAWNS.invokeExact(w(), handles, cap)
                    : (int) CendaEntities.COMMIT_DESPAWNS.invokeExact(w(), handles, cap);
                if (n < 0) {
                    throw new IllegalStateException(CendaEntities.lastError());
                }
                out.append(handles, n);
                if (n < cap) {
                    return;
                }
            }
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    public int state(long handle) {
        try {
            return (int) CendaEntities.STATE.invokeExact(w(), handle);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The entity's type id, or -1 when the handle is stale. */
    public int typeOf(long handle) {
        try {
            return (int) CendaEntities.TYPE_OF.invokeExact(w(), handle);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Entities in the world (live + removing). */
    public int liveCount() {
        return count(COUNT_LIVE);
    }

    public int pendingCount() {
        return count(COUNT_PENDING);
    }

    public int removingCount() {
        return count(COUNT_REMOVING);
    }

    private int count(int which) {
        try {
            return (int) CendaEntities.COUNT.invokeExact(w(), which);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The entities in the world in live order, into {@code out} (cleared first). */
    public void live(HandleList out) {
        try {
            int total = (int) CendaEntities.LIVE.invokeExact(w(), handles, (int) (handles.byteSize() / 8));
            if (total > handles.byteSize() / 8) {
                growHandles(total);
                total = (int) CendaEntities.LIVE.invokeExact(w(), handles, (int) (handles.byteSize() / 8));
            }
            out.clear();
            out.append(handles, total);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The queued (pending, not cancelled) entities in queue order, into a new array. Any thread; it
     * allocates its own buffer.
     */
    public long[] pending() {
        lifetime.readLock().lock();
        try (Arena call = Arena.ofConfined()) {
            if (world == null) {
                return new long[0];
            }
            int cap = 64;
            while (true) {
                MemorySegment buf = call.allocate(I64, cap);
                int total = (int) CendaEntities.PENDING.invokeExact(world, buf, cap);
                if (total <= cap) {
                    return buf.asSlice(0, total * 8L).toArray(I64);
                }
                cap = total + 16; // more were queued meanwhile: try again with room to spare
            }
        } catch (Throwable t) {
            throw rethrow(t);
        } finally {
            lifetime.readLock().unlock();
        }
    }

    // ---- bodies --------------------------------------------------------------------------------

    /**
     * Writes body {@code index} of the next {@link #syncBodies} batch. The body box is
     * [x - w/2, x + w/2] x [y - legHeight, y + height] x [z - l/2, z + l/2]; it is also the hit box
     * unless {@link #hitModel} follows.
     */
    public void body(int index, long handle, double x, double y, double z, float yaw,
                     float width, float height, float length, float legHeight, int flags) {
        long base = index * BODY_BYTES;
        if (base + BODY_BYTES > bodies.byteSize()) {
            MemorySegment grown = arena.allocate(Math.max(bodies.byteSize() * 2, base + BODY_BYTES), 8);
            grown.copyFrom(bodies);
            bodies = grown;
        }
        MemorySegment b = bodies;
        // ce_body (112 bytes): handle; double x, y, z; float yaw, width, height, length, leg; uint32
        // flags, hit_shape; float hit_yaw, hit_min[3], hit_max[3], hit_scale[3], hit_lift; reserved[2].
        b.set(I64, base, handle);
        b.set(F64, base + 8, x);
        b.set(F64, base + 16, y);
        b.set(F64, base + 24, z);
        b.set(F32, base + 32, yaw);
        b.set(F32, base + 36, width);
        b.set(F32, base + 40, height);
        b.set(F32, base + 44, length);
        b.set(F32, base + 48, legHeight);
        b.set(I32, base + 52, flags);
        for (long at = HIT_FIELDS; at < BODY_BYTES; at += 8) {
            b.set(I64, base + at, 0L); // hit_shape CE_HIT_BODY: the body box
        }
    }

    /**
     * Makes the hit box of body {@code index} (written with {@link #body} just before) its drawn model:
     * the model's rest-pose bounds in model space, scaled, turned by {@code yaw} degrees about Y and set
     * with their lowest point {@code lift} above the ground plane y - legHeight.
     */
    public void hitModel(int index, float minX, float minY, float minZ, float maxX, float maxY, float maxZ,
                         float scaleX, float scaleY, float scaleZ, float yaw, float lift) {
        writeHitModel(bodies, index * BODY_BYTES, minX, minY, minZ, maxX, maxY, maxZ, scaleX, scaleY, scaleZ, yaw, lift);
    }

    private static void writeHitModel(MemorySegment b, long base, float minX, float minY, float minZ,
                                      float maxX, float maxY, float maxZ, float scaleX, float scaleY, float scaleZ,
                                      float yaw, float lift) {
        b.set(I32, base + HIT_FIELDS, HIT_MODEL);
        b.set(F32, base + 60, yaw);
        b.set(F32, base + 64, minX);
        b.set(F32, base + 68, minY);
        b.set(F32, base + 72, minZ);
        b.set(F32, base + 76, maxX);
        b.set(F32, base + 80, maxY);
        b.set(F32, base + 84, maxZ);
        b.set(F32, base + 88, scaleX);
        b.set(F32, base + 92, scaleY);
        b.set(F32, base + 96, scaleZ);
        b.set(F32, base + 100, lift);
    }

    /**
     * The hit box {@link #hitModel} gives a body whose ground plane is at {@code feetY}, as
     * {minX, minY, minZ, maxX, maxY, maxZ}: the same native rule, for an entity in no world. Any thread.
     *
     * @throws IllegalStateException when the Cenda entity model is unavailable
     */
    public static double[] modelHitBox(double x, double feetY, double z, float minX, float minY, float minZ,
                                       float maxX, float maxY, float maxZ,
                                       float scaleX, float scaleY, float scaleZ, float yaw) {
        if (!CendaEntities.isAvailable()) {
            throw new IllegalStateException("Cenda entity model unavailable: " + CendaEntities.unavailableReason());
        }
        MemorySegment b = HIT_BOX_BODY.get(); // legs and lift stay 0
        try {
            b.set(F64, 8, x);
            b.set(F64, 16, feetY);
            b.set(F64, 24, z);
            writeHitModel(b, 0, minX, minY, minZ, maxX, maxY, maxZ, scaleX, scaleY, scaleZ, yaw, 0f);
            MemorySegment box = b.asSlice(BODY_BYTES);
            int rc = (int) CendaEntities.HIT_BOX.invokeExact(b, box);
            if (rc != 0) {
                throw new IllegalStateException("ce_hit_box: " + CendaEntities.lastError());
            }
            double[] out = new double[6];
            MemorySegment.copy(box, F64, 0, out, 0, 6);
            return out;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The entity's hit box as last pushed (frame coordinates) into {@code out6}, min then max; false when absent. */
    public boolean hitBoxOf(long handle, double[] out6) {
        try {
            if ((int) CendaEntities.BODY_GET.invokeExact(w(), handle, scratch) == 0
                || (int) CendaEntities.HIT_BOX.invokeExact(scratch, ray) != 0) {
                return false;
            }
            MemorySegment.copy(ray, F64, 0, out6, 0, 6);
            return true;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Pushes bodies 0..count-1 written with {@link #body}; returns how many named an entity. */
    public int syncBodies(int count) {
        try {
            return (int) CendaEntities.SYNC_BODIES.invokeExact(w(), bodies, count);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The entity's x, y, z (frame), yaw, width, height, length, legHeight into {@code out8}; false when
     * absent.
     */
    public boolean bodyOf(long handle, double[] out8) {
        try {
            MemorySegment b = scratch;
            if ((int) CendaEntities.BODY_GET.invokeExact(w(), handle, b) == 0) {
                return false;
            }
            out8[0] = b.get(F64, 8);
            out8[1] = b.get(F64, 16);
            out8[2] = b.get(F64, 24);
            for (int i = 0; i < 5; i++) {
                out8[3 + i] = b.get(F32, 32 + 4L * i);
            }
            return true;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The entity's body flags, or 0 when absent. */
    public int bodyFlags(long handle) {
        try {
            MemorySegment b = scratch;
            return (int) CendaEntities.BODY_GET.invokeExact(w(), handle, b) == 0 ? 0 : b.get(I32, 52);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    // ---- queries -------------------------------------------------------------------------------

    private MemorySegment filter(EntityFilter f) {
        if (f == null) {
            return MemorySegment.NULL;
        }
        filter.set(I32, 0, f.typeId());
        filter.set(I32, 4, f.requireFlags());
        filter.set(I32, 8, f.excludeFlags());
        filter.set(I32, 12, 0);
        filter.set(I64, 16, f.exclude());
        return filter;
    }

    /** Entities whose position is within {@code r} of (x, y, z), in live order, into {@code out}. */
    public void queryRadius(double x, double y, double z, double r, EntityFilter f, HandleList out) {
        try {
            MemorySegment fs = filter(f);
            int cap = (int) (handles.byteSize() / 8);
            int total = (int) CendaEntities.QUERY_RADIUS.invokeExact(w(), x, y, z, r, fs, handles, cap);
            if (total > cap) {
                growHandles(total);
                cap = (int) (handles.byteSize() / 8);
                total = (int) CendaEntities.QUERY_RADIUS.invokeExact(w(), x, y, z, r, fs, handles, cap);
            }
            out.clear();
            out.append(handles, total);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The entity nearest (x, y, z) within {@code maxR} ({@code Double.POSITIVE_INFINITY} = any), or 0.
     * Ties go to the entity that entered the world first.
     */
    public long queryNearest(double x, double y, double z, double maxR, EntityFilter f) {
        try {
            return (long) CendaEntities.QUERY_NEAREST.invokeExact(w(), x, y, z, maxR, filter(f), MemorySegment.NULL);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * Entities whose position satisfies min &lt;= p &lt; max on every axis; an axis from -inf to +inf is
     * not tested. Into {@code out}, live order.
     */
    public void queryBox(double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                         EntityFilter f, HandleList out) {
        boxQuery(KIND_BOX, minX, minY, minZ, maxX, maxY, maxZ, f, out);
    }

    /** Entities whose body box overlaps the box (strict), into {@code out}, live order. */
    public void queryAabb(double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                          EntityFilter f, HandleList out) {
        boxQuery(KIND_AABB, minX, minY, minZ, maxX, maxY, maxZ, f, out);
    }

    private void boxQuery(int kind, double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                          EntityFilter f, HandleList out) {
        try {
            MemorySegment box = scratch;
            box.set(F64, 0, minX);
            box.set(F64, 8, minY);
            box.set(F64, 16, minZ);
            box.set(F64, 24, maxX);
            box.set(F64, 32, maxY);
            box.set(F64, 40, maxZ);
            MemorySegment fs = filter(f);
            int cap = (int) (handles.byteSize() / 8);
            int total = invokeBox(kind, box, fs, cap);
            if (total > cap) {
                growHandles(total);
                cap = (int) (handles.byteSize() / 8);
                total = invokeBox(kind, box, fs, cap);
            }
            out.clear();
            out.append(handles, total);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private int invokeBox(int kind, MemorySegment box, MemorySegment fs, int cap) throws Throwable {
        return kind == KIND_BOX
            ? (int) CendaEntities.QUERY_BOX.invokeExact(w(), box, fs, handles, cap)
            : (int) CendaEntities.QUERY_AABB.invokeExact(w(), box, fs, handles, cap);
    }

    /** Every entity in the world matching the filter, live order, into {@code out}. */
    public void queryAll(EntityFilter f, HandleList out) {
        try {
            MemorySegment fs = filter(f);
            int cap = (int) (handles.byteSize() / 8);
            int total = (int) CendaEntities.QUERY_ALL.invokeExact(w(), fs, handles, cap);
            if (total > cap) {
                growHandles(total);
                cap = (int) (handles.byteSize() / 8);
                total = (int) CendaEntities.QUERY_ALL.invokeExact(w(), fs, handles, cap);
            }
            out.clear();
            out.append(handles, total);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The entities whose hit box, grown by {@code margin}, the ray origin + t * direction enters at
     * 0 &lt;= t &lt;= {@code maxT}, nearest first (ties: the one that entered the world first), into
     * {@code out}. The direction is not normalised: a segment is direction = to - from, maxT = 1.
     */
    public void queryRay(double ox, double oy, double oz, double dx, double dy, double dz, float maxT,
                         double margin, EntityFilter f, RayHits out) {
        try {
            ray.set(F64, 0, ox);
            ray.set(F64, 8, oy);
            ray.set(F64, 16, oz);
            ray.set(F64, 24, dx);
            ray.set(F64, 32, dy);
            ray.set(F64, 40, dz);
            MemorySegment direction = ray.asSlice(24);
            MemorySegment fs = filter(f);
            int cap = (int) (rayHits.byteSize() / RAY_HIT_BYTES);
            int total = (int) CendaEntities.QUERY_RAY.invokeExact(w(), ray, direction, maxT, margin, fs, rayHits, cap);
            if (total > cap) {
                cap = Math.max(cap * 2, total);
                rayHits = arena.allocate(RAY_HIT_BYTES * cap, 8);
                total = (int) CendaEntities.QUERY_RAY.invokeExact(w(), ray, direction, maxT, margin, fs, rayHits, cap);
            }
            out.set(rayHits, total);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private void growHandles(int atLeast) {
        long n = Math.max(handles.byteSize() / 8 * 2, atLeast);
        handles = arena.allocate(I64, n);
    }

    // ---- clip clocks ---------------------------------------------------------------------------

    /** Plays {@code clip} (restarting the state clock when it differs); false when the handle is stale. */
    public boolean clipSet(long handle, int clip, int flags) {
        try {
            return (int) CendaEntities.CLIP_SET.invokeExact(w(), handle, clip, flags) == 0;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Advances the continuous clock by {@code dtTotal} and the state clock by {@code dtState}. */
    public boolean clipAdvance(long handle, float dtTotal, float dtState) {
        try {
            return (int) CendaEntities.CLIP_ADVANCE.invokeExact(w(), handle, dtTotal, dtState) == 0;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The time to sample the entity's clip at, or NaN when the handle is stale. */
    public float clipTime(long handle) {
        try {
            return (float) CendaEntities.CLIP_TIME.invokeExact(w(), handle);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** The entity's clip clock, or null when the handle is stale. */
    public ClipState clip(long handle) {
        try {
            MemorySegment c = scratch;
            if ((int) CendaEntities.CLIP_GET.invokeExact(w(), handle, c) != 0) {
                return null;
            }
            return new ClipState(c.get(I32, 0), c.get(I32, 4), c.get(F32, 8), c.get(F32, 12));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Overwrites the entity's clip clock; false when the handle is stale. */
    public boolean clipPut(long handle, ClipState state) {
        try {
            MemorySegment c = scratch;
            c.set(I32, 0, state.clip());
            c.set(I32, 4, state.flags());
            c.set(F32, 8, state.stateTime());
            c.set(F32, 12, state.totalTime());
            return (int) CendaEntities.CLIP_PUT.invokeExact(w(), handle, c) == 0;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    static {
        // Layout guard: the scratch segment must hold the largest struct it is used for.
        assert TYPE_DESC_BYTES <= SCRATCH_BYTES && BODY_BYTES <= SCRATCH_BYTES && CLIP_BYTES <= SCRATCH_BYTES;
    }
}
