package com.openmason.engine.entity;

import com.openmason.engine.abi.EntityAbi;
import com.openmason.engine.abi.EntityAbi.ce_body;
import com.openmason.engine.abi.EntityAbi.ce_clip_state;
import com.openmason.engine.abi.EntityAbi.ce_filter;
import com.openmason.engine.abi.EntityAbi.ce_type_desc;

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
    public static final int STATE_NONE = EntityAbi.CE_STATE_NONE;
    public static final int STATE_PENDING = EntityAbi.CE_STATE_PENDING;
    public static final int STATE_LIVE = EntityAbi.CE_STATE_LIVE;
    public static final int STATE_REMOVING = EntityAbi.CE_STATE_REMOVING;
    public static final int STATE_RETIRED = EntityAbi.CE_STATE_RETIRED;

    /** Type ids are 0 .. MAX_TYPES-1. */
    public static final int MAX_TYPES = EntityAbi.CE_MAX_TYPES;

    private static final int COUNT_LIVE = EntityAbi.CE_COUNT_LIVE;
    private static final int COUNT_PENDING = EntityAbi.CE_COUNT_PENDING;
    private static final int COUNT_REMOVING = EntityAbi.CE_COUNT_REMOVING;

    private static final int KIND_SPAWNS = 0;
    private static final int KIND_DESPAWNS = 1;
    private static final int KIND_BOX = 0;
    private static final int KIND_AABB = 1;

    private static final int HIT_MODEL = EntityAbi.CE_HIT_MODEL; // ce_body.hit_shape: model bounds (0 = the body box)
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
        MemorySegment w = EntityAbi.ce_world_create(cellSize);
        if (w.equals(MemorySegment.NULL)) {
            throw new IllegalStateException("ce_world_create failed: " + CendaEntities.lastError());
        }
        return new EntityWorld(w);
    }

    /** The dense slot index a handle names (0-based); stable while the entity is in the world. */
    public static int slotOf(long handle) {
        return (int) (handle & 0xFFFFFFFFL) - 1;
    }

    private record Destroy(MemorySegment world) implements Runnable {
        @Override
        public void run() {
            try {
                EntityAbi.ce_world_destroy(world);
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
        int rc = EntityAbi.ce_set_origin(w(), ox, oy, oz);
        if (rc != 0) {
            throw new IllegalStateException("ce_set_origin: " + CendaEntities.lastError());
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
            ce_type_desc.set_width(d, desc.width());
            ce_type_desc.set_height(d, desc.height());
            ce_type_desc.set_length(d, desc.length());
            ce_type_desc.set_leg_height(d, desc.legHeight());
            ce_type_desc.set_flags(d, desc.flags());
            MemorySegment model = desc.modelId() == null ? MemorySegment.NULL : call.allocateFrom(desc.modelId());
            int rc = EntityAbi.ce_type_define(w(), typeId, d, model);
            if (rc != 0) {
                throw new IllegalArgumentException("ce_type_define(" + typeId + "): " + CendaEntities.lastError());
            }
        }
    }

    /** The type's descriptor, or null when it is not defined. */
    public EntityTypeDesc type(int typeId) {
        int ok = EntityAbi.ce_type_get(w(), typeId, scratch);
        if (ok == 0) {
            return null;
        }
        MemorySegment id = EntityAbi.ce_type_model_id(w(), typeId);
        String modelId = id.equals(MemorySegment.NULL) ? null : id.reinterpret(Integer.MAX_VALUE).getString(0);
        return new EntityTypeDesc(ce_type_desc.get_width(scratch), ce_type_desc.get_height(scratch), ce_type_desc.get_length(scratch),
            ce_type_desc.get_leg_height(scratch), ce_type_desc.get_flags(scratch), modelId);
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
            return EntityAbi.ce_spawn(world, typeId, flags, x, y, z, yaw);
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
            return EntityAbi.ce_despawn(world, handle) == 1;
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
        while (true) {
            int n = kind == KIND_SPAWNS
                ? EntityAbi.ce_commit_spawns(w(), handles, cap)
                : EntityAbi.ce_commit_despawns(w(), handles, cap);
            if (n < 0) {
                throw new IllegalStateException(CendaEntities.lastError());
            }
            out.append(handles, n);
            if (n < cap) {
                return;
            }
        }
    }

    public int state(long handle) {
        return EntityAbi.ce_state(w(), handle);
    }

    /** The entity's type id, or -1 when the handle is stale. */
    public int typeOf(long handle) {
        return EntityAbi.ce_type_of(w(), handle);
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
        return EntityAbi.ce_count(w(), which);
    }

    /** The entities in the world in live order, into {@code out} (cleared first). */
    public void live(HandleList out) {
        int total = EntityAbi.ce_live(w(), handles, (int) (handles.byteSize() / 8));
        if (total > handles.byteSize() / 8) {
            growHandles(total);
            total = EntityAbi.ce_live(w(), handles, (int) (handles.byteSize() / 8));
        }
        out.clear();
        out.append(handles, total);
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
                int total = EntityAbi.ce_pending(world, buf, cap);
                if (total <= cap) {
                    return buf.asSlice(0, total * 8L).toArray(I64);
                }
                cap = total + 16; // more were queued meanwhile: try again with room to spare
            }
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
        ce_body.set_handle(b, base, handle);
        ce_body.set_x(b, base, x);
        ce_body.set_y(b, base, y);
        ce_body.set_z(b, base, z);
        ce_body.set_yaw(b, base, yaw);
        ce_body.set_width(b, base, width);
        ce_body.set_height(b, base, height);
        ce_body.set_length(b, base, length);
        ce_body.set_leg_height(b, base, legHeight);
        ce_body.set_flags(b, base, flags);
        b.asSlice(base + ce_body.hit_shape, BODY_BYTES - ce_body.hit_shape).fill((byte) 0); // CE_HIT_BODY: the body box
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
        ce_body.set_hit_shape(b, base, HIT_MODEL);
        ce_body.set_hit_yaw(b, base, yaw);
        ce_body.set_hit_min(b, base, 0, minX);
        ce_body.set_hit_min(b, base, 1, minY);
        ce_body.set_hit_min(b, base, 2, minZ);
        ce_body.set_hit_max(b, base, 0, maxX);
        ce_body.set_hit_max(b, base, 1, maxY);
        ce_body.set_hit_max(b, base, 2, maxZ);
        ce_body.set_hit_scale(b, base, 0, scaleX);
        ce_body.set_hit_scale(b, base, 1, scaleY);
        ce_body.set_hit_scale(b, base, 2, scaleZ);
        ce_body.set_hit_lift(b, base, lift);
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
        ce_body.set_x(b, x);
        ce_body.set_y(b, feetY);
        ce_body.set_z(b, z);
        writeHitModel(b, 0, minX, minY, minZ, maxX, maxY, maxZ, scaleX, scaleY, scaleZ, yaw, 0f);
        MemorySegment box = b.asSlice(BODY_BYTES);
        int rc = EntityAbi.ce_hit_box(b, box);
        if (rc != 0) {
            throw new IllegalStateException("ce_hit_box: " + CendaEntities.lastError());
        }
        double[] out = new double[6];
        MemorySegment.copy(box, F64, 0, out, 0, 6);
        return out;
    }

    /** The entity's hit box as last pushed (frame coordinates) into {@code out6}, min then max; false when absent. */
    public boolean hitBoxOf(long handle, double[] out6) {
        if (EntityAbi.ce_body_get(w(), handle, scratch) == 0
            || EntityAbi.ce_hit_box(scratch, ray) != 0) {
            return false;
        }
        MemorySegment.copy(ray, F64, 0, out6, 0, 6);
        return true;
    }

    /** Pushes bodies 0..count-1 written with {@link #body}; returns how many named an entity. */
    public int syncBodies(int count) {
        return EntityAbi.ce_sync_bodies(w(), bodies, count);
    }

    /**
     * The entity's x, y, z (frame), yaw, width, height, length, legHeight into {@code out8}; false when
     * absent.
     */
    public boolean bodyOf(long handle, double[] out8) {
        MemorySegment b = scratch;
        if (EntityAbi.ce_body_get(w(), handle, b) == 0) {
            return false;
        }
        out8[0] = ce_body.get_x(b);
        out8[1] = ce_body.get_y(b);
        out8[2] = ce_body.get_z(b);
        out8[3] = ce_body.get_yaw(b);
        out8[4] = ce_body.get_width(b);
        out8[5] = ce_body.get_height(b);
        out8[6] = ce_body.get_length(b);
        out8[7] = ce_body.get_leg_height(b);
        return true;
    }

    /** The entity's body flags, or 0 when absent. */
    public int bodyFlags(long handle) {
        MemorySegment b = scratch;
        return EntityAbi.ce_body_get(w(), handle, b) == 0 ? 0 : ce_body.get_flags(b);
    }

    // ---- queries -------------------------------------------------------------------------------

    private MemorySegment filter(EntityFilter f) {
        if (f == null) {
            return MemorySegment.NULL;
        }
        ce_filter.set_type_id(filter, f.typeId());
        ce_filter.set_require_flags(filter, f.requireFlags());
        ce_filter.set_exclude_flags(filter, f.excludeFlags());
        ce_filter.set_reserved(filter, 0);
        ce_filter.set_exclude(filter, f.exclude());
        return filter;
    }

    /** Entities whose position is within {@code r} of (x, y, z), in live order, into {@code out}. */
    public void queryRadius(double x, double y, double z, double r, EntityFilter f, HandleList out) {
        MemorySegment fs = filter(f);
        int cap = (int) (handles.byteSize() / 8);
        int total = EntityAbi.ce_query_radius(w(), x, y, z, r, fs, handles, cap);
        if (total > cap) {
            growHandles(total);
            cap = (int) (handles.byteSize() / 8);
            total = EntityAbi.ce_query_radius(w(), x, y, z, r, fs, handles, cap);
        }
        out.clear();
        out.append(handles, total);
    }

    /**
     * The entity nearest (x, y, z) within {@code maxR} ({@code Double.POSITIVE_INFINITY} = any), or 0.
     * Ties go to the entity that entered the world first.
     */
    public long queryNearest(double x, double y, double z, double maxR, EntityFilter f) {
        return EntityAbi.ce_query_nearest(w(), x, y, z, maxR, filter(f), MemorySegment.NULL);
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
    }

    private int invokeBox(int kind, MemorySegment box, MemorySegment fs, int cap) {
        return kind == KIND_BOX
            ? EntityAbi.ce_query_box(w(), box, fs, handles, cap)
            : EntityAbi.ce_query_aabb(w(), box, fs, handles, cap);
    }

    /** Every entity in the world matching the filter, live order, into {@code out}. */
    public void queryAll(EntityFilter f, HandleList out) {
        MemorySegment fs = filter(f);
        int cap = (int) (handles.byteSize() / 8);
        int total = EntityAbi.ce_query_all(w(), fs, handles, cap);
        if (total > cap) {
            growHandles(total);
            cap = (int) (handles.byteSize() / 8);
            total = EntityAbi.ce_query_all(w(), fs, handles, cap);
        }
        out.clear();
        out.append(handles, total);
    }

    /**
     * The entities whose hit box, grown by {@code margin}, the ray origin + t * direction enters at
     * 0 &lt;= t &lt;= {@code maxT}, nearest first (ties: the one that entered the world first), into
     * {@code out}. The direction is not normalised: a segment is direction = to - from, maxT = 1.
     */
    public void queryRay(double ox, double oy, double oz, double dx, double dy, double dz, float maxT,
                         double margin, EntityFilter f, RayHits out) {
        ray.set(F64, 0, ox);
        ray.set(F64, 8, oy);
        ray.set(F64, 16, oz);
        ray.set(F64, 24, dx);
        ray.set(F64, 32, dy);
        ray.set(F64, 40, dz);
        MemorySegment direction = ray.asSlice(24);
        MemorySegment fs = filter(f);
        int cap = (int) (rayHits.byteSize() / RAY_HIT_BYTES);
        int total = EntityAbi.ce_query_ray(w(), ray, direction, maxT, margin, fs, rayHits, cap);
        if (total > cap) {
            cap = Math.max(cap * 2, total);
            rayHits = arena.allocate(RAY_HIT_BYTES * cap, 8);
            total = EntityAbi.ce_query_ray(w(), ray, direction, maxT, margin, fs, rayHits, cap);
        }
        out.set(rayHits, total);
    }

    private void growHandles(int atLeast) {
        long n = Math.max(handles.byteSize() / 8 * 2, atLeast);
        handles = arena.allocate(I64, n);
    }

    // ---- clip clocks ---------------------------------------------------------------------------

    /** Plays {@code clip} (restarting the state clock when it differs); false when the handle is stale. */
    public boolean clipSet(long handle, int clip, int flags) {
        return EntityAbi.ce_clip_set(w(), handle, clip, flags) == 0;
    }

    /** Advances the continuous clock by {@code dtTotal} and the state clock by {@code dtState}. */
    public boolean clipAdvance(long handle, float dtTotal, float dtState) {
        return EntityAbi.ce_clip_advance(w(), handle, dtTotal, dtState) == 0;
    }

    /** The time to sample the entity's clip at, or NaN when the handle is stale. */
    public float clipTime(long handle) {
        return EntityAbi.ce_clip_time(w(), handle);
    }

    /** The entity's clip clock, or null when the handle is stale. */
    public ClipState clip(long handle) {
        MemorySegment c = scratch;
        if (EntityAbi.ce_clip_get(w(), handle, c) != 0) {
            return null;
        }
        return new ClipState(ce_clip_state.get_clip(c), ce_clip_state.get_flags(c), ce_clip_state.get_state_time(c), ce_clip_state.get_total_time(c));
    }

    /** Overwrites the entity's clip clock; false when the handle is stale. */
    public boolean clipPut(long handle, ClipState state) {
        MemorySegment c = scratch;
        ce_clip_state.set_clip(c, state.clip());
        ce_clip_state.set_flags(c, state.flags());
        ce_clip_state.set_state_time(c, state.stateTime());
        ce_clip_state.set_total_time(c, state.totalTime());
        return EntityAbi.ce_clip_put(w(), handle, c) == 0;
    }

    static {
        // Layout guard: the scratch segment must hold the largest struct it is used for.
        assert TYPE_DESC_BYTES <= SCRATCH_BYTES && BODY_BYTES <= SCRATCH_BYTES && CLIP_BYTES <= SCRATCH_BYTES;
    }
}
