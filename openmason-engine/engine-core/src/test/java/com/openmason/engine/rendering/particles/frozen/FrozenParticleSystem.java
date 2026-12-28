package com.openmason.engine.rendering.particles.frozen;

// The Java simulation as it was when the native one replaced it (OpenMason #200). The reference of ParticleParityTest: never edit.

import com.openmason.engine.rendering.particles.ParticleEffect;
import com.openmason.engine.rendering.particles.ParticleCollider;

import java.util.Arrays;
import java.util.IdentityHashMap;
import java.util.Objects;
import java.util.function.ToIntFunction;

public final class FrozenParticleSystem {

        public static final int MAX_CAPACITY = 1 << 20;
        public static final float MAX_STEP = 0.25f;
        public static final int INITIAL_SLOTS = 256;
        public static final int EVENT_CAPACITY = 8192;
        static final float COLLISION_STEP = 0.4f;
        static final float IMPACT_SPEED = 1f;

    private final int capacity;
    private int slots;
    private int live;

    // ---- particle state (structure of arrays, `slots` long) ----
    public float[] px, py, pz;
    public float[] vx, vy, vz;
    public float[] age, invLife;
    public float[] size0, size1;
    public float[] rot, spin;
        public int[] tint;
    public short[] effectId;
        short[] frameOffset;
        int[] owner;

        static final int OWNER_DERIVED = 0xFF;

        interface OwnerListener {
        void spawned(int owner, int count);

                void died(int owner, float x, float y, float z, float vx, float vy, float vz);

                void collided(int owner, float x, float y, float z, float vx, float vy, float vz);

                void cleared();

                default void retired(int owner, int count) {
        }

                default void deathEvent(int owner, float x, float y, float z, float vx, float vy, float vz) {
        }
    }

    private OwnerListener ownerListener;

    // ---- effects ----
    private FrozenCompiledEffect[] effects = new FrozenCompiledEffect[8];
    private int effectCount;
    private final IdentityHashMap<ParticleEffect, FrozenCompiledEffect> compiled = new IdentityHashMap<>();

    // ---- emitters ----
    private FrozenParticleEmitter[] emitters = new FrozenParticleEmitter[8];
    private int emitterCount;

    // ---- sub-emitter event queue ----
    private final short[] evEffect = new short[EVENT_CAPACITY];
    private final int[] evCount = new int[EVENT_CAPACITY];
    private final int[] evOwner = new int[EVENT_CAPACITY];
        private final int[] evKey = new int[EVENT_CAPACITY];
        private final float[] evExpected = new float[EVENT_CAPACITY];
        private boolean keyedEvents;
    private final int[] sortA = new int[EVENT_CAPACITY], sortB = new int[EVENT_CAPACITY];
    private final int[] sortCount = new int[1 << 11];
    private final int[] scratchI = new int[EVENT_CAPACITY];
    private final float[] scratchF = new float[EVENT_CAPACITY];
    private final float[] evX = new float[EVENT_CAPACITY], evY = new float[EVENT_CAPACITY], evZ = new float[EVENT_CAPACITY];
    private final float[] evVx = new float[EVENT_CAPACITY], evVy = new float[EVENT_CAPACITY], evVz = new float[EVENT_CAPACITY];
    private int evTail;

    // ---- environment ----
    private double anchorX, anchorY, anchorZ;
    private double viewerX, viewerY, viewerZ;
    private boolean hasViewer;
    private float windX, windY, windZ;
    private ParticleCollider collider = ParticleCollider.NONE;
    private ToIntFunction<String> sprites = name -> -1;
    private final FrozenParticleRandom random;
        private final FrozenParticleRandom programRandom;
    private final FrozenFxVm vm;
        boolean referenceIntegrator;
    private float stepDt;

    // ---- custom attribute columns (FX graphs), shared by name across effects ----
    private String[] customNames = new String[0];
    private float[][] custom = new float[0][];

    // ---- per-step grouping of particles by effect (batch path) ----
    private int[] order = new int[0];
    private int[] groupStart = new int[8];
    private int[] groupFill = new int[8];

    // ---- stats ----
    private long spawnedTotal, droppedTotal, lodSkippedTotal, eventsDroppedTotal;

    // ---- GPU simulation (OM #100) ----
        private double time;

    public FrozenParticleSystem(int capacity) {
        this(capacity, 0x5EED_0F_FA57L);
    }

    public FrozenParticleSystem(int capacity, long seed) {
        if (capacity < 1 || capacity > MAX_CAPACITY) {
            throw new IllegalArgumentException("capacity must be in [1, " + MAX_CAPACITY + "]: " + capacity);
        }
        this.capacity = capacity;
        random = new FrozenParticleRandom(seed);
        programRandom = new FrozenParticleRandom(seed ^ 0x6A09E667F3BCC909L);
        vm = new FrozenFxVm(this, programRandom);
        allocate(Math.min(capacity, INITIAL_SLOTS));
    }

    private void allocate(int n) {
        slots = n;
        px = grow(px, n);
        py = grow(py, n);
        pz = grow(pz, n);
        vx = grow(vx, n);
        vy = grow(vy, n);
        vz = grow(vz, n);
        age = grow(age, n);
        invLife = grow(invLife, n);
        size0 = grow(size0, n);
        size1 = grow(size1, n);
        rot = grow(rot, n);
        spin = grow(spin, n);
        tint = tint == null ? new int[n] : Arrays.copyOf(tint, n);
        effectId = effectId == null ? new short[n] : Arrays.copyOf(effectId, n);
        frameOffset = frameOffset == null ? new short[n] : Arrays.copyOf(frameOffset, n);
        owner = owner == null ? new int[n] : Arrays.copyOf(owner, n);
        order = new int[n];
        for (int c = 0; c < custom.length; c++) {
            custom[c] = Arrays.copyOf(custom[c], n);
        }
    }

        int[] customColumns(String[] names) {
        int[] cols = new int[names.length];
        for (int k = 0; k < names.length; k++) {
            int found = -1;
            for (int c = 0; c < customNames.length; c++) {
                if (customNames[c].equals(names[k])) {
                    found = c;
                    break;
                }
            }
            if (found < 0) {
                found = customNames.length;
                customNames = Arrays.copyOf(customNames, found + 1);
                customNames[found] = names[k];
                custom = Arrays.copyOf(custom, found + 1);
                custom[found] = new float[slots];
            }
            cols[k] = found;
        }
        return cols;
    }

    float[] customColumn(int c) {
        return custom[c];
    }

    private static float[] grow(float[] a, int n) {
        return a == null ? new float[n] : Arrays.copyOf(a, n);
    }

    private void ensureSlots(int needed) {
        if (needed > slots) {
            allocate(Math.min(capacity, Math.max(needed, slots * 2)));
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Configuration and stats
    // ------------------------------------------------------------------------------------------------

        public int capacity() { return capacity; }
        public int allocatedSlots() { return slots; }
    public int liveCount() { return live; }
    public int emitterCount() { return emitterCount; }
        public long spawnedTotal() { return spawnedTotal; }
        public long droppedTotal() { return droppedTotal; }
        public long lodSkippedTotal() { return lodSkippedTotal; }
        public long eventsDroppedTotal() { return eventsDroppedTotal; }
        public long memoryBytes() { return (long) slots * (12 * 4 + 4 + 2 + 2 + 4 + 4 + 4L * custom.length); }

        public int liveCount(ParticleEffect effect) {
        FrozenCompiledEffect c = compiled.get(effect);
        return c == null ? 0 : c.live;
    }

    public double anchorX() { return anchorX; }
    public double anchorY() { return anchorY; }
    public double anchorZ() { return anchorZ; }

        public void setAnchor(double x, double y, double z) {
        float dx = (float) (x - anchorX), dy = (float) (y - anchorY), dz = (float) (z - anchorZ);
        anchorX = x;
        anchorY = y;
        anchorZ = z;
        if (dx == 0f && dy == 0f && dz == 0f) {
            return;
        }
        for (int i = 0; i < live; i++) {
            px[i] -= dx;
            py[i] -= dy;
            pz[i] -= dz;
        }
    }

        public void setViewer(double x, double y, double z) {
        viewerX = x;
        viewerY = y;
        viewerZ = z;
        hasViewer = true;
    }

        public void clearViewer() {
        hasViewer = false;
    }

        public void setWind(float x, float y, float z) {
        windX = x;
        windY = y;
        windZ = z;
    }

    public void setCollider(ParticleCollider collider) {
        this.collider = collider == null ? ParticleCollider.NONE : collider;
    }

        public void setSeed(long seed) {
        random.setSeed(seed);
        programRandom.setSeed(seed ^ 0x6A09E667F3BCC909L);
    }

        public void clearParticles() {
        live = 0;
        evTail = 0;
        keyedEvents = false;
        for (int k = 0; k < effectCount; k++) {
            effects[k].live = 0;
        }
        if (ownerListener != null) {
            ownerListener.cleared();
        }
    }

        void retagOwners(int slotTag, int[] map) {
        for (int i = 0; i < live; i++) {
            int o = owner[i];
            if (o >>> 8 != slotTag) {
                continue;
            }
            int e = o & 0xFF;
            if (e == OWNER_DERIVED) {
                continue;
            }
            int to = e < map.length ? map[e] : -1;
            owner[i] = (slotTag << 8) | (to < 0 ? OWNER_DERIVED : to);
        }
    }

        void clearOwners() {
        Arrays.fill(owner, 0, live, 0);
    }

    void setOwnerListener(OwnerListener listener) {
        if (listener != null && ownerListener != null && ownerListener != listener) {
            throw new IllegalStateException("this particle system is already driven by another FrozenFxWorld");
        }
        ownerListener = listener;
    }

        public void clear() {
        clearParticles();
        for (int i = 0; i < emitterCount; i++) {
            emitters[i].removed = true;
            emitters[i] = null;
        }
        emitterCount = 0;
    }

    // ------------------------------------------------------------------------------------------------
    // Effects and emitters
    // ------------------------------------------------------------------------------------------------

        public void register(ParticleEffect effect) {
        compile(effect);
    }

    FrozenCompiledEffect compile(ParticleEffect effect) {
        Objects.requireNonNull(effect, "effect");
        FrozenCompiledEffect c = compiled.get(effect);
        if (c != null) {
            return c;
        }
        // Children first: an effect's sub-emitter targets are compiled before it (records are acyclic).
        FrozenCompiledEffect[] targets = new FrozenCompiledEffect[effect.subEmitters().size()];
        for (int i = 0; i < targets.length; i++) {
            targets[i] = compile(effect.subEmitters().get(i).effect());
        }
        if (effectCount >= Short.MAX_VALUE) {
            throw new IllegalStateException("too many distinct effects in one particle system");
        }
        c = new FrozenCompiledEffect(effect, effectCount, targets, this);
        reserve(c);
        c.resolve(sprites);
        if (effectCount == effects.length) {
            effects = Arrays.copyOf(effects, effects.length * 2);
        }
        effects[effectCount++] = c;
        compiled.put(effect, c);
        return c;
    }

        public boolean replace(ParticleEffect old, ParticleEffect updated) {
        Objects.requireNonNull(updated, "updated");
        FrozenCompiledEffect previous = compiled.get(old);
        if (previous == null || old == updated) {
            return false;
        }
        FrozenCompiledEffect[] targets = new FrozenCompiledEffect[updated.subEmitters().size()];
        for (int i = 0; i < targets.length; i++) {
            ParticleEffect child = updated.subEmitters().get(i).effect();
            targets[i] = child == old ? null : compile(child);
        }
        FrozenCompiledEffect c = new FrozenCompiledEffect(updated, previous.id, targets, this);
        reserve(c);
        c.resolve(sprites);
        for (int i = 0; i < targets.length; i++) {
            if (targets[i] == null) {
                targets[i] = c; // an effect spawning itself after the swap (records can't, editors can)
            }
        }
        c.live = previous.live;
        effects[previous.id] = c;
        compiled.remove(old);
        compiled.put(updated, c);
        for (int k = 0; k < effectCount; k++) {
            FrozenCompiledEffect[] subs = effects[k].subTarget;
            for (int s = 0; s < subs.length; s++) {
                if (subs[s] == previous) {
                    subs[s] = c;
                }
            }
        }
        for (int k = 0; k < emitterCount; k++) {
            if (emitters[k].effect == previous) {
                emitters[k].effect = c;
            }
        }
        return true;
    }

        public void setSprites(ToIntFunction<String> layers) {
        ToIntFunction<String> next = layers;
        if (next == sprites) {
            return;
        }
        sprites = next;
        for (int k = 0; k < effectCount; k++) {
            effects[k].resolve(next);
        }
    }


    private void reserve(FrozenCompiledEffect c) {
        vm.reserve(c.spawnProgram);
        vm.reserve(c.updateProgram);
        vm.reserve(c.emitterProgram);
        // Called before the new effect is counted: room for it plus the prefix-sum sentinel.
        if (groupStart.length < effectCount + 2) {
            groupStart = Arrays.copyOf(groupStart, Math.max(groupStart.length * 2, effectCount + 2));
            groupFill = Arrays.copyOf(groupFill, groupStart.length);
        }
    }

        float emitterRate(FrozenCompiledEffect c, float emitterAge, float dt) {
        return c.emitterProgram == null ? c.rate : vm.runEmitter(c.emitterProgram, c, emitterAge, dt, windX, windY, windZ);
    }

    FrozenCompiledEffect effect(int id) {
        return effects[id];
    }

    int effectCount() {
        return effectCount;
    }

    public FrozenParticleEmitter createEmitter(ParticleEffect effect, double x, double y, double z) {
        FrozenParticleEmitter e = new FrozenParticleEmitter(this, compile(effect), x, y, z);
        if (emitterCount == emitters.length) {
            emitters = Arrays.copyOf(emitters, emitters.length * 2);
        }
        emitters[emitterCount++] = e;
        return e;
    }

    void removeEmitter(FrozenParticleEmitter e) {
        if (e.removed) {
            return;
        }
        e.removed = true;
        for (int i = 0; i < emitterCount; i++) {
            if (emitters[i] == e) {
                emitters[i] = emitters[--emitterCount];
                emitters[emitterCount] = null;
                return;
            }
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Spawning
    // ------------------------------------------------------------------------------------------------

        public int burst(ParticleEffect effect, double x, double y, double z, int count) {
        FrozenCompiledEffect c = compile(effect);
        int n = spawn(c, rel(x, anchorX), rel(y, anchorY), rel(z, anchorZ), c.dirX, c.dirY, c.dirZ,
                count, 0xFFFFFFFF, 0f, 0f, 0f, 0f, 0, 1f, 1f);
        flushEvents();
        return n;
    }

        public int burst(ParticleEffect effect, double x, double y, double z,
                     float dirX, float dirY, float dirZ, int count, int tint) {
        FrozenCompiledEffect c = compile(effect);
        float len = (float) Math.sqrt(dirX * dirX + dirY * dirY + dirZ * dirZ);
        float dx = c.dirX, dy = c.dirY, dz = c.dirZ;
        if (len >= 1e-6f) {
            dx = dirX / len;
            dy = dirY / len;
            dz = dirZ / len;
        }
        int n = spawn(c, rel(x, anchorX), rel(y, anchorY), rel(z, anchorZ), dx, dy, dz, count, tint, 0f, 0f, 0f, 0f,
                0, 1f, 1f);
        flushEvents();
        return n;
    }

        int emit(FrozenParticleEmitter em, int count, float preAge) {
        FrozenCompiledEffect e = em.effect;
        return spawn(e, rel(em.x, anchorX), rel(em.y, anchorY), rel(em.z, anchorZ),
                em.launchX(), em.launchY(), em.launchZ(), count, em.tint, preAge, 0f, 0f, 0f, 0, 1f, 1f);
    }

        int spawnOwned(FrozenCompiledEffect e, double x, double y, double z, float dx, float dy, float dz, int count,
                   int tintRgba, float preAge, float ivx, float ivy, float ivz, int ownerTag,
                   float sizeScale, float speedScale) {
        return spawn(e, rel(x, anchorX), rel(y, anchorY), rel(z, anchorZ), dx, dy, dz, count, tintRgba, preAge,
                ivx, ivy, ivz, ownerTag, sizeScale, speedScale);
    }

    void flushSubEvents() {
        flushEvents();
    }

    int emitBurst(FrozenParticleEmitter em, int count) {
        int n = emit(em, count, 0f);
        flushEvents();
        return n;
    }

    private static float rel(double world, double anchor) {
        return (float) (world - anchor);
    }

        private int spawn(FrozenCompiledEffect e, float ox, float oy, float oz, float dx, float dy, float dz,
                      int count, int tintRgba, float preAge, float ivx, float ivy, float ivz,
                      int ownerTag, float sizeScale, float speedScale) {
        if (count <= 0) {
            return 0;
        }
        FrozenParticleRandom r = random;
        if (e.lodDistance > 0f && hasViewer) {
            double ddx = anchorX + ox - viewerX, ddy = anchorY + oy - viewerY, ddz = anchorZ + oz - viewerZ;
            float dist = (float) Math.sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
            if (dist > e.lodDistance) {
                float keep = Math.max(0f, 2f - dist / e.lodDistance);
                float expected = count * keep;
                int thinned = (int) expected;
                if (r.nextFloat() < expected - thinned) {
                    thinned++;
                }
                lodSkippedTotal += count - thinned;
                count = thinned;
                if (count == 0) {
                    return 0;
                }
            }
        }
        int room = Math.min((int) (capacity * e.budgetFraction) - live, e.maxLive - e.live);
        int n = Math.max(0, Math.min(count, room));
        droppedTotal += count - n;
        if (n == 0) {
            return 0;
        }
        spawnedTotal += n;
        ensureSlots(live + n);
        e.live += n;
        if (ownerTag != 0 && ownerListener != null) {
            ownerListener.spawned(ownerTag, n);
        }

        // Basis around the launch direction: precomputed for the effect's own direction.
        float ux, uy, uz, wx, wy, wz;
        if (dx == e.dirX && dy == e.dirY && dz == e.dirZ) {
            ux = e.uX; uy = e.uY; uz = e.uZ; wx = e.vX; wy = e.vY; wz = e.vZ;
        } else {
            float hx, hy, hz;
            if (Math.abs(dx) < 0.9f) { hx = 1f; hy = 0f; hz = 0f; } else { hx = 0f; hy = 1f; hz = 0f; }
            ux = dy * hz - dz * hy; uy = dz * hx - dx * hz; uz = dx * hy - dy * hx;
            float ul = (float) Math.sqrt(ux * ux + uy * uy + uz * uz);
            ux /= ul; uy /= ul; uz /= ul;
            wx = dy * uz - dz * uy; wy = dz * ux - dx * uz; wz = dx * uy - dy * ux;
        }
        float oneMinusCos = 1f - e.cosSpread;
        short id = (short) e.id;
        int first = live;

        for (int k = 0; k < n; k++) {
            int i = live++;
            // ---- position within the emitter shape ----
            float sx = 0f, sy = 0f, sz = 0f;
            switch (e.shape) {
                case POINT -> { }
                case SPHERE -> {
                    // Uniform in the ball: random direction × r·cbrt(u).
                    float cz = 2f * r.nextFloat() - 1f;
                    float phi = r.nextFloat() * (float) (2 * Math.PI);
                    float sr = (float) Math.sqrt(Math.max(0f, 1f - cz * cz));
                    float rad = e.radius * (float) Math.cbrt(r.nextFloat());
                    sx = (float) Math.cos(phi) * sr * rad;
                    sy = cz * rad;
                    sz = (float) Math.sin(phi) * sr * rad;
                }
                case BOX -> {
                    sx = (r.nextFloat() * 2f - 1f) * e.halfX;
                    sy = (r.nextFloat() * 2f - 1f) * e.halfY;
                    sz = (r.nextFloat() * 2f - 1f) * e.halfZ;
                }
                case DISC -> {
                    float phi = r.nextFloat() * (float) (2 * Math.PI);
                    float rad = e.radius * (float) Math.sqrt(r.nextFloat());
                    sx = (float) Math.cos(phi) * rad;
                    sz = (float) Math.sin(phi) * rad;
                }
            }
            // ---- launch velocity: uniform in the spread cone around the direction ----
            float cosT = 1f - r.nextFloat() * oneMinusCos;
            float sinT = (float) Math.sqrt(Math.max(0f, 1f - cosT * cosT));
            float phi = r.nextFloat() * (float) (2 * Math.PI);
            float cp = (float) Math.cos(phi) * sinT, sp = (float) Math.sin(phi) * sinT;
            float speed = r.range(e.speedMin, e.speedSpan) * speedScale;
            float lvx = (dx * cosT + ux * cp + wx * sp) * speed + ivx;
            float lvy = (dy * cosT + uy * cp + wy * sp) * speed + ivy;
            float lvz = (dz * cosT + uz * cp + wz * sp) * speed + ivz;

            float born = preAge > 0f ? r.nextFloat() * preAge : 0f;
            px[i] = ox + sx + lvx * born;
            py[i] = oy + sy + lvy * born;
            pz[i] = oz + sz + lvz * born;
            vx[i] = lvx;
            vy[i] = lvy;
            vz[i] = lvz;
            age[i] = born;
            invLife[i] = 1f / r.range(e.lifeMin, e.lifeSpan);
            size0[i] = r.range(e.startSizeMin, e.startSizeSpan) * sizeScale;
            size1[i] = r.range(e.endSizeMin, e.endSizeSpan) * sizeScale;
            rot[i] = r.range(e.rotMin, e.rotSpan);
            spin[i] = r.range(e.spinMin, e.spinSpan);
            tint[i] = e.colorJitter > 0f ? scaleRgb(tintRgba, 1f - e.colorJitter * r.nextFloat()) : tintRgba;
            effectId[i] = id;
            owner[i] = ownerTag;
            frameOffset[i] = (short) (e.textured && !e.animate && e.frameCount > 1 ? r.nextInt(e.frameCount) : 0);
            if (e.hasBirth) {
                queueSubs(e, FrozenCompiledEffect.TRIGGER_BIRTH, i, 0f, 0);
            }
        }
        float[] defaults = e.customDefaults;
        for (int k = 0; k < defaults.length; k++) {
            Arrays.fill(custom[e.customColumns[k]], first, first + n, defaults[k]);
        }
        if (e.spawnProgram != null) {
            vm.runParticles(e.spawnProgram, e, null, first, n, stepDt, windX, windY, windZ);
        }
        return n;
    }

        // ------------------------------------------------------------------------------------------------
    // Sub-emitter events
    // ------------------------------------------------------------------------------------------------

        private void queueSubs(FrozenCompiledEffect e, int trigger, int i, float dt, int key) {
        int[] triggers = e.subTrigger;
        for (int s = 0; s < triggers.length; s++) {
            if (triggers[s] != trigger) {
                continue;
            }
            int count = e.subCount[s];
            if (trigger == FrozenCompiledEffect.TRIGGER_TRAIL) {
                float expected = e.subRate[s] * dt;
                count = (int) expected;
                if (random.nextFloat() < expected - count) {
                    count++;
                }
                if (count == 0) {
                    continue;
                }
            }
            if (evTail == EVENT_CAPACITY) {
                eventsDroppedTotal++;
                droppedTotal += count;
                continue;
            }
            int q = evTail++;
            float inherit = e.subInherit[s];
            evEffect[q] = (short) e.subTarget[s].id;
            evCount[q] = count;
            int o = owner[i];
            evOwner[q] = o == 0 ? 0 : o | OWNER_DERIVED;
            evKey[q] = key;
            evExpected[q] = Float.NaN;
            evX[q] = px[i];
            evY[q] = py[i];
            evZ[q] = pz[i];
            evVx[q] = vx[i] * inherit;
            evVy[q] = vy[i] * inherit;
            evVz[q] = vz[i] * inherit;
        }
    }

        void queueTrail(FrozenCompiledEffect e, int i, float dt) {
        int[] triggers = e.subTrigger;
        for (int s = 0; s < triggers.length; s++) {
            if (triggers[s] != FrozenCompiledEffect.TRIGGER_TRAIL) {
                continue;
            }
            float expected = e.subRate[s] * dt;
            if (evTail == EVENT_CAPACITY) {
                eventsDroppedTotal++;
                droppedTotal += (int) expected;
                continue;
            }
            int q = evTail++;
            float inherit = e.subInherit[s];
            evEffect[q] = (short) e.subTarget[s].id;
            evCount[q] = 0;
            int o = owner[i];
            evOwner[q] = o == 0 ? 0 : o | OWNER_DERIVED;
            evKey[q] = 2 * i + 1;
            evExpected[q] = expected;
            evX[q] = px[i];
            evY[q] = py[i];
            evZ[q] = pz[i];
            evVx[q] = vx[i] * inherit;
            evVy[q] = vy[i] * inherit;
            evVz[q] = vz[i] * inherit;
        }
    }

        private void orderKeyedEvents() {
        int n = evTail;
        boolean sorted = true;
        for (int q = 1; q < n && sorted; q++) {
            sorted = evKey[q - 1] <= evKey[q];
        }
        if (!sorted) {
            int[] src = sortA, dst = sortB;
            for (int q = 0; q < n; q++) {
                src[q] = q;
            }
            for (int shift = 0; shift < 22; shift += 11) {
                int[] count = sortCount;
                Arrays.fill(count, 0);
                for (int q = 0; q < n; q++) {
                    count[(evKey[src[q]] >>> shift) & 2047]++;
                }
                int sum = 0;
                for (int b = 0; b < count.length; b++) {
                    int c = count[b];
                    count[b] = sum;
                    sum += c;
                }
                for (int q = 0; q < n; q++) {
                    int e = src[q];
                    dst[count[(evKey[e] >>> shift) & 2047]++] = e;
                }
                int[] t = src;
                src = dst;
                dst = t;
            }
            permute(src, n);
        }
        int w = 0;
        for (int q = 0; q < n; q++) {
            float expected = evExpected[q];
            if (!Float.isNaN(expected)) {
                int count = (int) expected;
                if (random.nextFloat() < expected - count) {
                    count++;
                }
                if (count == 0) {
                    continue;
                }
                evCount[q] = count;
            }
            if (w != q) {
                evEffect[w] = evEffect[q];
                evCount[w] = evCount[q];
                evOwner[w] = evOwner[q];
                evKey[w] = evKey[q];
                evExpected[w] = evExpected[q];
                evX[w] = evX[q];
                evY[w] = evY[q];
                evZ[w] = evZ[q];
                evVx[w] = evVx[q];
                evVy[w] = evVy[q];
                evVz[w] = evVz[q];
            }
            w++;
        }
        evTail = w;
    }

    private void permute(int[] perm, int n) {
        int[] ti = scratchI;
        float[] tf = scratchF;
        for (int q = 0; q < n; q++) ti[q] = evEffect[perm[q]];
        for (int q = 0; q < n; q++) evEffect[q] = (short) ti[q];
        for (int q = 0; q < n; q++) ti[q] = evCount[perm[q]];
        System.arraycopy(ti, 0, evCount, 0, n);
        for (int q = 0; q < n; q++) ti[q] = evOwner[perm[q]];
        System.arraycopy(ti, 0, evOwner, 0, n);
        for (int q = 0; q < n; q++) ti[q] = evKey[perm[q]];
        System.arraycopy(ti, 0, evKey, 0, n);
        permute(evExpected, perm, n, tf);
        permute(evX, perm, n, tf);
        permute(evY, perm, n, tf);
        permute(evZ, perm, n, tf);
        permute(evVx, perm, n, tf);
        permute(evVy, perm, n, tf);
        permute(evVz, perm, n, tf);
    }

    private static void permute(float[] a, int[] perm, int n, float[] tmp) {
        for (int q = 0; q < n; q++) tmp[q] = a[perm[q]];
        System.arraycopy(tmp, 0, a, 0, n);
    }

        private void flushEvents() {
        if (keyedEvents) {
            keyedEvents = false;
            orderKeyedEvents();
        }
        for (int q = 0; q < evTail; q++) {
            FrozenCompiledEffect target = effects[evEffect[q]];
            spawn(target, evX[q], evY[q], evZ[q], target.dirX, target.dirY, target.dirZ, evCount[q],
                    0xFFFFFFFF, 0f, evVx[q], evVy[q], evVz[q], evOwner[q], 1f, 1f);
        }
        evTail = 0;
    }

    // ------------------------------------------------------------------------------------------------
    // Simulation
    // ------------------------------------------------------------------------------------------------

        public void update(float dt) {
        if (!(dt > 0f)) {
            return;
        }
        if (dt > MAX_STEP) {
            dt = MAX_STEP;
        }
        stepDt = dt;
        time += dt;
        if (referenceIntegrator) {
            for (int k = 0; k < effectCount; k++) {
                FrozenCompiledEffect c = effects[k];
                c.dragMul = c.drag == 0f ? 1f : (float) Math.exp(-c.drag * dt);
            }
            integrate(dt);
        } else {
            step(dt);
        }
        flushEvents();
        runEmitters(dt);
        flushEvents();
    }

    private void runEmitters(float dt) {
        // Backwards: an emitter that removes itself swaps in one already processed.
        for (int k = emitterCount - 1; k >= 0; k--) {
            FrozenParticleEmitter em = emitters[k];
            if (!em.active) {
                continue;
            }
            float step = dt;
            boolean stops = false;
            if (em.remaining > 0f) {
                if (em.remaining <= dt) {
                    step = em.remaining;
                    stops = true;
                }
                em.remaining -= dt;
            }
            float rate = em.effect.emitterProgram == null ? em.effect.rate : emitterRate(em.effect, em.age, step);
            em.age += dt;
            em.accumulator += rate * em.rateScale * step;
            int n = (int) em.accumulator;
            if (n > 0) {
                em.accumulator -= n;
                emit(em, n, step);
            }
            if (stops) {
                em.active = false;
                em.remaining = 0f;
                if (em.removeWhenStopped) {
                    removeEmitter(em);
                }
            }
        }
    }

        private void step(float dt) {
        final FrozenCompiledEffect[] effects = this.effects;
        int i = 0;
        while (i < live) {
            FrozenCompiledEffect e = effects[effectId[i]];
            float a = age[i] + dt;
            if (a * invLife[i] >= 1f) {
                if (e.hasDeath) {
                    queueSubs(e, FrozenCompiledEffect.TRIGGER_DEATH, i, 0f, 2 * i);
                }
                int o = owner[i];
                if (o != 0 && ownerListener != null) {
                    ownerListener.died(o, px[i], py[i], pz[i], vx[i], vy[i], vz[i]);
                }
                kill(i);
                continue;
            }
            age[i] = a;
            i++;
        }
        keyedEvents = true;
        int n = live;
        if (n == 0) {
            return;
        }
        int[] start = groupStart, fill = groupFill;
        Arrays.fill(start, 0, effectCount + 1, 0);
        for (int k = 0; k < n; k++) {
            start[effectId[k] + 1]++;
        }
        for (int k = 0; k < effectCount; k++) {
            start[k + 1] += start[k];
        }
        System.arraycopy(start, 0, fill, 0, effectCount);
        int[] ord = order;
        for (int k = 0; k < n; k++) {
            ord[fill[effectId[k]]++] = k;
        }
        for (int k = 0; k < effectCount; k++) {
            int count = start[k + 1] - start[k];
            if (count > 0) {
                FrozenCompiledEffect e = effects[k];
                vm.runParticles(e.updateProgram, e, ord, start[k], count, dt, windX, windY, windZ);
            }
        }
    }

        void moveParticle(int i, FrozenCompiledEffect e, float nvx, float nvy, float nvz, float dt) {
        if (collider != ParticleCollider.NONE) {
            collide(i, e, age[i] * invLife[i], nvx, nvy, nvz, dt);
        } else {
            px[i] += nvx * dt;
            py[i] += nvy * dt;
            pz[i] += nvz * dt;
            vx[i] = nvx;
            vy[i] = nvy;
            vz[i] = nvz;
        }
    }

        private void integrate(float dt) {
        final FrozenCompiledEffect[] effects = this.effects;
        final boolean anyCollider = collider != ParticleCollider.NONE;

        int i = 0;
        while (i < live) {
            FrozenCompiledEffect e = effects[effectId[i]];
            float a = age[i] + dt;
            if (a * invLife[i] >= 1f) {
                if (e.hasDeath) {
                    queueSubs(e, FrozenCompiledEffect.TRIGGER_DEATH, i, 0f, 0);
                }
                int o = owner[i];
                if (o != 0 && ownerListener != null) {
                    ownerListener.died(o, px[i], py[i], pz[i], vx[i], vy[i], vz[i]);
                }
                kill(i);
                continue; // the swapped-in particle is processed at the same index
            }
            age[i] = a;
            float m = e.dragMul;
            float nvx = (vx[i] + (e.gravityX + windX * e.wind) * dt) * m;
            float nvy = (vy[i] + (e.gravityY + windY * e.wind) * dt) * m;
            float nvz = (vz[i] + (e.gravityZ + windZ * e.wind) * dt) * m;
            if (e.collides && anyCollider) {
                collide(i, e, a * invLife[i], nvx, nvy, nvz, dt);
            } else {
                px[i] += nvx * dt;
                py[i] += nvy * dt;
                pz[i] += nvz * dt;
                vx[i] = nvx;
                vy[i] = nvy;
                vz[i] = nvz;
            }
            rot[i] += spin[i] * dt;
            if (e.hasTrail) {
                queueSubs(e, FrozenCompiledEffect.TRIGGER_TRAIL, i, dt, 0);
            }
            i++;
        }
    }

        private void collide(int i, FrozenCompiledEffect e, float t, float nvx, float nvy, float nvz, float dt) {
        float radius = 0.5f * (size0[i] + (size1[i] - size0[i]) * t) * e.sizeScale(t);
        float dx = nvx * dt, dy = nvy * dt, dz = nvz * dt;
        float longest = Math.max(Math.abs(dx), Math.max(Math.abs(dy), Math.abs(dz)));
        int steps = longest > COLLISION_STEP ? Math.min(16, (int) Math.ceil(longest / COLLISION_STEP)) : 1;
        float sx = dx / steps, sy = dy / steps, sz = dz / steps;
        float x = px[i], y = py[i], z = pz[i];
        boolean hitX = false, hitY = false, hitZ = false;
        float impact = 0f;
        for (int s = 0; s < steps; s++) {
            if (!hitX && sx != 0f) {
                float tx = x + sx;
                if (blocked(tx + Math.copySign(radius, sx), y, z)) {
                    hitX = true;
                    impact = Math.max(impact, Math.abs(nvx));
                    nvx = -nvx * e.bounce;
                } else {
                    x = tx;
                }
            }
            if (!hitY && sy != 0f) {
                float ty = y + sy;
                if (blocked(x, ty + Math.copySign(radius, sy), z)) {
                    hitY = true;
                    impact = Math.max(impact, Math.abs(nvy));
                    boolean landed = sy < 0f;
                    nvy = -nvy * e.bounce;
                    if (landed) {
                        // Snap onto the surface (block or partial-block top) instead of hovering a step above it.
                        y = Math.min(y, (float) (lastBlockedTop - anchorY) + radius + 1e-4f);
                        nvx *= e.friction;
                        nvz *= e.friction;
                        if (nvy < 0.5f) {
                            nvy = 0f; // settle instead of micro-bouncing
                        }
                    }
                } else {
                    y = ty;
                }
            }
            if (!hitZ && sz != 0f) {
                float tz = z + sz;
                if (blocked(x, y, tz + Math.copySign(radius, sz))) {
                    hitZ = true;
                    impact = Math.max(impact, Math.abs(nvz));
                    nvz = -nvz * e.bounce;
                } else {
                    z = tz;
                }
            }
        }
        px[i] = x;
        py[i] = y;
        pz[i] = z;
        vx[i] = nvx;
        vy[i] = nvy;
        vz[i] = nvz;
        if (impact > IMPACT_SPEED) {
            if (e.hasCollision) {
                queueSubs(e, FrozenCompiledEffect.TRIGGER_COLLISION, i, 0f, 2 * i + 1);
            }
            int o = owner[i];
            if (o != 0 && ownerListener != null) {
                ownerListener.collided(o, x, y, z, nvx, nvy, nvz);
            }
        }
    }

        private double lastBlockedTop;

        private boolean blocked(float x, float y, float z) {
        double wy = anchorY + y;
        int iy = (int) Math.floor(wy);
        float h = collider.solidHeight((int) Math.floor(anchorX + x), iy, (int) Math.floor(anchorZ + z));
        if (h <= 0f || (h < 1f && wy - iy >= h)) {
            return false;
        }
        lastBlockedTop = iy + Math.min(h, 1f);
        return true;
    }

    private void kill(int i) {
        effects[effectId[i]].live--;
        int last = --live;
        if (i == last) {
            return;
        }
        px[i] = px[last];
        py[i] = py[last];
        pz[i] = pz[last];
        vx[i] = vx[last];
        vy[i] = vy[last];
        vz[i] = vz[last];
        age[i] = age[last];
        invLife[i] = invLife[last];
        size0[i] = size0[last];
        size1[i] = size1[last];
        rot[i] = rot[last];
        spin[i] = spin[last];
        tint[i] = tint[last];
        effectId[i] = effectId[last];
        frameOffset[i] = frameOffset[last];
        owner[i] = owner[last];
        for (float[] c : custom) {
            c[i] = c[last];
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Read access (tools, debug overlays, tests)
    // ------------------------------------------------------------------------------------------------

        public double worldX(int i) { return anchorX + px[checkLive(i)]; }
    public double worldY(int i) { return anchorY + py[checkLive(i)]; }
    public double worldZ(int i) { return anchorZ + pz[checkLive(i)]; }
        public float lifeFraction(int i) { return age[checkLive(i)] * invLife[i]; }
    public ParticleEffect effectOf(int i) { return effects[effectId[checkLive(i)]].source; }
        int ownerOf(int i) { return owner[checkLive(i)]; }
    FrozenCompiledEffect compiled(ParticleEffect effect) { return compile(effect); }
        public FrozenFxProgram updateProgram(ParticleEffect effect) { return compile(effect).updateProgram; }
        public float customAttribute(int i, String name) {
        checkLive(i);
        for (int c = 0; c < customNames.length; c++) {
            if (customNames[c].equals(name)) {
                return custom[c][i];
            }
        }
        throw new IllegalArgumentException("no custom attribute '" + name + "'");
    }
    FrozenParticleRandom random() { return random; }

    private int checkLive(int i) {
        if (i < 0 || i >= live) {
            throw new IndexOutOfBoundsException("particle " + i + " of " + live);
        }
        return i;
    }

    // ------------------------------------------------------------------------------------------------
    // Colour helpers (0xRRGGBBAA)
    // ------------------------------------------------------------------------------------------------

    static int scaleRgb(int c, float s) {
        int r = Math.round((c >>> 24) * s);
        int g = Math.round(((c >>> 16) & 0xFF) * s);
        int b = Math.round(((c >>> 8) & 0xFF) * s);
        return (r << 24) | (g << 16) | (b << 8) | (c & 0xFF);
    }

    public FrozenFxProgram program(ParticleEffect effect, int stage) {
        FrozenCompiledEffect c = compile(effect);
        return stage == 0 ? c.spawnProgram : stage == 1 ? c.updateProgram : c.emitterProgram;
    }
}
