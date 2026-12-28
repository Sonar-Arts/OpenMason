package com.openmason.engine.rendering.particles.frozen;

// The Java simulation as it was when the native one replaced it (OpenMason #200). The reference of ParticleParityTest: never edit.

import com.openmason.engine.rendering.particles.ParticleEffect;
import com.openmason.engine.rendering.particles.FxSystem;
import com.openmason.engine.rendering.particles.FxEmitter;
import com.openmason.engine.rendering.particles.FxBinding;
import com.openmason.engine.rendering.particles.FxLight;

import java.util.Arrays;
import java.util.IdentityHashMap;
import java.util.Objects;

public final class FrozenFxWorld implements AutoCloseable {

        public static final int DEFAULT_MAX_INSTANCES = 4096;
        public static final int MAX_INSTANCES = 1 << 22;
        public static final int EVENT_CAPACITY = 4096;

    static final FxBinding.Target[] TARGETS = FxBinding.Target.values();

    private final FrozenParticleSystem system;
    private final int maxInstances;
    private final FrozenParticleSystem.OwnerListener listener = new Listener();
    private Host host = (i, w, x, y, z, v) -> { };

    private FrozenFxInstance[] slots = new FrozenFxInstance[16];
    private int slotCount;
    private int[] free = new int[16];
    private int freeCount;
    private int[] active = new int[16];
    private int activeCount;
    private final IdentityHashMap<FxSystem, FrozenCompiledFx> compiled = new IdentityHashMap<>();
    private final FrozenParticleRandom random = new FrozenParticleRandom(0xF0C0FFEEL);
    private int seedCounter;
        private int maxEmitters, maxParams;

    // ---- event queue ----
    private final int[] qSlot = new int[EVENT_CAPACITY];
    private final int[] qHandler = new int[EVENT_CAPACITY];
    private final boolean[] qAtInstance = new boolean[EVENT_CAPACITY];
    private final double[] qX = new double[EVENT_CAPACITY], qY = new double[EVENT_CAPACITY], qZ = new double[EVENT_CAPACITY];
    private final float[] qVx = new float[EVENT_CAPACITY], qVy = new float[EVENT_CAPACITY], qVz = new float[EVENT_CAPACITY];
    private int qTail;

    // ---- stats ----
    private long eventsDroppedTotal;
    private long playsRefusedTotal;
    private long eventsHandledTotal;
    private boolean closed;

    public FrozenFxWorld(FrozenParticleSystem system) {
        this(system, DEFAULT_MAX_INSTANCES);
    }

    public FrozenFxWorld(FrozenParticleSystem system, int maxInstances) {
        this.system = Objects.requireNonNull(system, "system");
        if (maxInstances < 1 || maxInstances > MAX_INSTANCES) {
            throw new IllegalArgumentException("maxInstances must be in [1, " + MAX_INSTANCES + "]: " + maxInstances);
        }
        this.maxInstances = maxInstances;
        system.setOwnerListener(listener);
    }

    public FrozenParticleSystem system() { return system; }

    public void setHost(Host host) {
        this.host = host;
    }

        public int instanceCount() { return activeCount; }
        int pooledInstances() { return slotCount; }
        public long eventsDroppedTotal() { return eventsDroppedTotal; }
        public long eventsHandledTotal() { return eventsHandledTotal; }
        public long playsRefusedTotal() { return playsRefusedTotal; }

        public void register(FxSystem fx) {
        compile(fx);
        for (ParticleEffect e : fx.emitters().stream().map(FxEmitter::effect).toList()) {
            system.register(e);
        }
    }

    private FrozenCompiledFx compile(FxSystem fx) {
        FrozenCompiledFx c = compiled.get(Objects.requireNonNull(fx, "fx"));
        if (c == null) {
            c = new FrozenCompiledFx(fx);
            compiled.put(fx, c);
            maxEmitters = Math.max(maxEmitters, c.emitters);
            maxParams = Math.max(maxParams, c.paramNames.length);
        }
        return c;
    }

        public FrozenFxInstance play(FxSystem fx, double x, double y, double z) {
        checkOpen();
        FrozenCompiledFx c = compile(fx);
        if (activeCount >= maxInstances) {
            playsRefusedTotal++;
            return null;
        }
        FrozenFxInstance inst;
        if (freeCount > 0) {
            inst = slots[free[--freeCount]];
        } else {
            if (slotCount == slots.length) {
                slots = Arrays.copyOf(slots, slots.length * 2);
                free = Arrays.copyOf(free, slots.length);
                active = Arrays.copyOf(active, slots.length);
            }
            inst = new FrozenFxInstance(this, slotCount);
            slots[slotCount++] = inst;
        }
        seedCounter += 0x9E3779B9;
        inst.assign(c, x, y, z, seedCounter, maxEmitters, maxParams);
        active[activeCount++] = inst.slot;
        return inst;
    }

        public boolean fire(FxSystem fx, double x, double y, double z) {
        FrozenFxInstance inst = play(fx, x, y, z);
        if (inst == null) {
            return false;
        }
        inst.release();
        return true;
    }

        void retarget(FrozenFxInstance inst, FxSystem next) {
        checkOpen();
        FrozenCompiledFx old = inst.fx;
        if (old.source == next) {
            return;
        }
        FrozenCompiledFx c = compile(next);
        int[] map = new int[old.emitters];
        for (int e = 0; e < old.emitters; e++) {
            map[e] = c.emitterIndex(old.source.emitters().get(e).name());
        }
        inst.adopt(c, map, maxEmitters, maxParams);
        system.retagOwners(inst.slot + 1, map);
        boolean stillUsed = false;
        for (int k = 0; k < activeCount && !stillUsed; k++) {
            stillUsed = slots[active[k]].fx == old;
        }
        if (!stillUsed) {
            compiled.remove(old.source); // an editor retargets on every edit: do not keep each version
        }
    }

        public void stopAll(float fadeSeconds) {
        for (int k = 0; k < activeCount; k++) {
            slots[active[k]].stop(fadeSeconds);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Frame
    // ------------------------------------------------------------------------------------------------

        public void update(float dt) {
        checkOpen();
        if (!(dt > 0f)) {
            return;
        }
        if (dt > FrozenParticleSystem.MAX_STEP) {
            dt = FrozenParticleSystem.MAX_STEP;
        }
        for (int k = 0; k < activeCount; k++) {
            startCycles(slots[active[k]]);
        }
        system.flushSubEvents();
        system.update(dt);
        handleEvents();
        for (int k = 0; k < activeCount; k++) {
            advance(slots[active[k]], dt);
        }
        system.flushSubEvents();
        // Backwards: retiring swaps the last active entry into this position.
        for (int k = activeCount - 1; k >= 0; k--) {
            FrozenFxInstance inst = slots[active[k]];
            if (!inst.retained && !inst.isAlive()) {
                inst.inUse = false;
                active[k] = active[--activeCount];
                free[freeCount++] = inst.slot;
            }
        }
    }

        private void startCycles(FrozenFxInstance inst) {
        if (inst.dirty) {
            inst.resolve();
        }
        FrozenCompiledFx f = inst.fx;
        if (!inst.started) {
            inst.started = true;
            playCues(inst, f.playCues);
        }
        if (inst.stopping || inst.tracksDone) {
            return;
        }
        double t = inst.time;
        for (int e = 0; e < f.emitters; e++) {
            while (!inst.done[e]) {
                double start = inst.nextCycleStart(e);
                if (start > t) {
                    break;
                }
                inst.cycleStart[e] = start;
                inst.cycle[e]++;
                inst.active[e] = f.duration[e] > 0f;
                int n = Math.round(f.burst[e] * inst.ch[e * FrozenCompiledFx.CHANNELS + FrozenCompiledFx.CH_BURST]);
                if (n > 0) {
                    spawn(inst, e, inst.x + inst.offCh[e * 3], inst.y + inst.offCh[e * 3 + 1],
                            inst.z + inst.offCh[e * 3 + 2], n, 0f, 0f, 0f, 0f);
                }
                playCues(inst, f.startCues[e]);
                if (!inst.active[e] && f.loops[e] != 0 && inst.cycle[e] >= f.loops[e]) {
                    inst.done[e] = true;
                }
            }
        }
        finishIfDone(inst);
    }

        private void advance(FrozenFxInstance inst, float dt) {
        if (inst.dirty) {
            inst.resolve();
        }
        FrozenCompiledFx f = inst.fx;
        double t0 = inst.time, t1 = t0 + dt;
        if (!inst.tracksDone) {
            float mul = inst.emissionMul();
            for (int e = 0; e < f.emitters; e++) {
                if (!inst.active[e]) {
                    continue;
                }
                double start = inst.cycleStart[e];
                double end = start + f.duration[e];
                // The whole frame inside the cycle is exactly dt (keeps single-emitter systems bit-identical).
                float span = start <= t0 && end >= t1 ? dt : (float) (Math.min(end, t1) - Math.max(start, t0));
                if (span > 0f) {
                    float rate = inst.ch[e * FrozenCompiledFx.CHANNELS + FrozenCompiledFx.CH_RATE] * mul;
                    FrozenCompiledEffect c = system.compiled(f.effects[e]);
                    float spawnRate = system.emitterRate(c, (float) (t0 - start), dt);
                    inst.acc[e] += spawnRate * rate * span;
                    int n = (int) inst.acc[e];
                    if (n > 0) {
                        inst.acc[e] -= n;
                        spawn(inst, e, inst.x + inst.offCh[e * 3], inst.y + inst.offCh[e * 3 + 1],
                                inst.z + inst.offCh[e * 3 + 2], n, span, 0f, 0f, 0f);
                    }
                }
                if (end <= t1) {
                    inst.active[e] = false;
                    if (f.loops[e] != 0 && inst.cycle[e] >= f.loops[e]) {
                        inst.done[e] = true;
                    }
                }
            }
            if (inst.stopping) {
                inst.fadeLeft -= dt;
                if (inst.fadeLeft <= 0f) {
                    inst.fadeLeft = 0f;
                    inst.endTracks();
                }
            }
        }
        inst.time = t1;
        finishIfDone(inst);
    }

    private void finishIfDone(FrozenFxInstance inst) {
        if (!inst.tracksDone && inst.allDone()) {
            inst.tracksDone = true;
        }
        if (inst.tracksDone && !inst.stopCuesFired) {
            inst.stopCuesFired = true;
            playCues(inst, inst.fx.stopCues);
        }
    }

    private void playCues(FrozenFxInstance inst, int[] cues) {
        FrozenCompiledFx f = inst.fx;
        for (int c : cues) {
            host.heard(inst, "sound:" + f.cueSound[c], inst.x, inst.y, inst.z, f.cueVolume[c] * inst.volume);
        }
    }

        private void spawn(FrozenFxInstance inst, int e, double x, double y, double z, int count, float preAge,
                       float ivx, float ivy, float ivz) {
        FrozenCompiledFx f = inst.fx;
        FrozenCompiledEffect c = system.compiled(f.effects[e]);
        float dx = inst.dirCh[e * 3], dy, dz;
        if (Float.isNaN(dx)) {
            dx = c.dirX;
            dy = c.dirY;
            dz = c.dirZ;
        } else {
            dy = inst.dirCh[e * 3 + 1];
            dz = inst.dirCh[e * 3 + 2];
        }
        int o = e * FrozenCompiledFx.CHANNELS;
        int owner = ((inst.slot + 1) << 8) | e;
        system.spawnOwned(c, x, y, z, dx, dy, dz, count, inst.tintCh[e], preAge, ivx, ivy, ivz, owner,
                inst.ch[o + FrozenCompiledFx.CH_SIZE], inst.ch[o + FrozenCompiledFx.CH_SPEED]);
    }

    // ------------------------------------------------------------------------------------------------
    // Events
    // ------------------------------------------------------------------------------------------------

    void raise(FrozenFxInstance inst, int[] handlers) {
        for (int h : handlers) {
            enqueue(inst, h, true, inst.x, inst.y, inst.z, 0f, 0f, 0f);
        }
    }

    private void enqueue(FrozenFxInstance inst, int handler, boolean atInstance, double x, double y, double z,
                         float vx, float vy, float vz) {
        float chance = inst.fx.hChance[handler];
        if (chance < 1f && random.nextFloat() >= chance) {
            return;
        }
        if (qTail == EVENT_CAPACITY) {
            eventsDroppedTotal++;
            return;
        }
        int q = qTail++;
        qSlot[q] = inst.slot;
        qHandler[q] = handler;
        qAtInstance[q] = atInstance;
        qX[q] = x;
        qY[q] = y;
        qZ[q] = z;
        qVx[q] = vx;
        qVy[q] = vy;
        qVz[q] = vz;
    }

    private void handleEvents() {
        int n = qTail;
        for (int q = 0; q < n; q++) {
            FrozenFxInstance inst = slots[qSlot[q]];
            if (!inst.inUse) {
                continue;
            }
            FrozenCompiledFx f = inst.fx;
            int h = qHandler[q];
            double x = qX[q], y = qY[q], z = qZ[q];
            int target = f.hSpawn[h];
            if (target >= 0 && f.hCount[h] > 0) {
                double sx = x, sy = y, sz = z;
                if (qAtInstance[q]) {
                    sx = inst.x + inst.offCh[target * 3];
                    sy = inst.y + inst.offCh[target * 3 + 1];
                    sz = inst.z + inst.offCh[target * 3 + 2];
                }
                float inherit = f.hInherit[h];
                spawn(inst, target, sx, sy, sz, f.hCount[h], 0f, qVx[q] * inherit, qVy[q] * inherit, qVz[q] * inherit);
            }
            if (f.hForward[h] != null) {
                host.heard(inst, "event:" + f.hForward[h], x, y, z, 1f);
            }
            if (f.hSound[h] != null) {
                host.heard(inst, "sound:" + f.hSound[h], x, y, z, inst.volume);
            }
        }
        eventsHandledTotal += n;
        qTail = 0;
        system.flushSubEvents();
    }

        private final class Listener implements FrozenParticleSystem.OwnerListener {
        @Override
        public void spawned(int owner, int count) {
            slots[(owner >>> 8) - 1].live += count;
        }

        @Override
        public void died(int owner, float x, float y, float z, float vx, float vy, float vz) {
            FrozenFxInstance inst = slots[(owner >>> 8) - 1];
            inst.live--;
            int e = owner & 0xFF;
            if (e != FrozenParticleSystem.OWNER_DERIVED) {
                route(inst, inst.fx.deathHandlers[e], x, y, z, vx, vy, vz);
            }
        }

        @Override
        public void collided(int owner, float x, float y, float z, float vx, float vy, float vz) {
            int e = owner & 0xFF;
            if (e != FrozenParticleSystem.OWNER_DERIVED) {
                FrozenFxInstance inst = slots[(owner >>> 8) - 1];
                route(inst, inst.fx.collisionHandlers[e], x, y, z, vx, vy, vz);
            }
        }

        @Override
        public void retired(int owner, int count) {
            FrozenFxInstance inst = slots[(owner >>> 8) - 1];
            inst.live = Math.max(0, inst.live - count);
        }

        @Override
        public void deathEvent(int owner, float x, float y, float z, float vx, float vy, float vz) {
            int e = owner & 0xFF;
            if (e != FrozenParticleSystem.OWNER_DERIVED) {
                FrozenFxInstance inst = slots[(owner >>> 8) - 1];
                route(inst, inst.fx.deathHandlers[e], x, y, z, vx, vy, vz);
            }
        }

        @Override
        public void cleared() {
            for (int k = 0; k < activeCount; k++) {
                slots[active[k]].live = 0;
            }
            qTail = 0;
        }

        private void route(FrozenFxInstance inst, int[] handlers, float x, float y, float z, float vx, float vy, float vz) {
            if (handlers.length == 0) {
                return;
            }
            double wx = system.anchorX() + x, wy = system.anchorY() + y, wz = system.anchorZ() + z;
            for (int h : handlers) {
                enqueue(inst, h, false, wx, wy, wz, vx, vy, vz);
            }
        }
    }

    // ------------------------------------------------------------------------------------------------
    // Lights
    // ------------------------------------------------------------------------------------------------

        public void forEachLight(LightSink sink) {
        for (int k = 0; k < activeCount; k++) {
            FrozenFxInstance inst = slots[active[k]];
            FxLight light = inst.fx.light;
            if (light == null || !inst.isAlive()) {
                continue;
            }
            if (inst.dirty) {
                inst.resolve();
            }
            float intensity = inst.lightIntensity * curve(light, inst.time) * inst.emissionMul()
                    * inst.flicker(light.flicker(), light.flickerHz());
            if (intensity <= 0f) {
                continue;
            }
            sink.light(inst, inst.x + light.offsetX(), inst.y + light.offsetY(), inst.z + light.offsetZ(),
                    inst.lightR, inst.lightG, inst.lightB, intensity, light.radius());
        }
    }

    private void checkOpen() {
        if (closed) {
            throw new IllegalStateException("FX world is closed");
        }
    }

        @Override
    public void close() {
        if (closed) {
            return;
        }
        closed = true;
        system.setOwnerListener(null);
        system.clearOwners();
        for (int k = 0; k < activeCount; k++) {
            slots[active[k]].inUse = false;
        }
        activeCount = 0;
    }

    private static float curve(FxLight light, double age) {
        var keys = light.keys();
        int n = keys.size();
        if (n == 0) {
            return 1f;
        }
        double t = age;
        if (light.loopKeys()) {
            double period = keys.get(n - 1).time();
            t = age - period * Math.floor(age / period);
        }
        if (t <= keys.get(0).time()) {
            return keys.get(0).value();
        }
        for (int i = 1; i < n; i++) {
            FxLight.Key b = keys.get(i);
            if (t <= b.time()) {
                FxLight.Key a = keys.get(i - 1);
                float span = b.time() - a.time();
                return span <= 0f ? b.value() : a.value() + (b.value() - a.value()) * (float) ((t - a.time()) / span);
            }
        }
        return keys.get(n - 1).value();
    }

    /** {@code FxHost} and {@code FxLightSink} for a frozen instance. */
    public interface Host {
        void heard(FrozenFxInstance instance, String what, double x, double y, double z, float volume);
    }

    public interface LightSink {
        void light(FrozenFxInstance instance, double x, double y, double z, float r, float g, float b, float intensity,
                   float radius);
    }
}
