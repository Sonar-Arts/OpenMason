package com.openmason.engine.replication;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;

import static com.openmason.engine.replication.MasonReplication.check;
import static com.openmason.engine.replication.MasonReplication.rethrow;

/**
 * A client's mirror of what a {@link ReplicationServer} tells it ({@code mrp_client_*}, OpenMason #135). It turns
 * packets into calls on a {@link Listener}, which keeps the host's copies.
 *
 * <p><b>Threads.</b> {@link #receive} and {@link #update} belong to one thread; the rest may be called from any. Freed
 * once unreachable.
 */
public final class ReplicationClient {

    /** What must happen to the host's copies, in order. A call that throws is logged; the next ones still come. */
    public interface Listener {
        /** Whether copies can be made now. While not, new entities wait, and are kept up to date meanwhile. */
        boolean ready();

        /**
         * A new entity. {@link #integer} and {@link #text} follow for each field that is not at its default.
         *
         * @return false when no copy can be made just now: it is offered again later, as it is then
         */
        boolean spawned(int id, int type, double x, double y, double z, float yaw, String data);

        void despawned(int id);

        /** The next snapshot of its motion. {@code absolute}: it may be a jump, not a step. */
        void moved(int id, double x, double y, double z, float yaw, boolean absolute);

        void integer(int id, int field, long value);

        void text(int id, int field, String value);
    }

    private static final Logger LOGGER = LoggerFactory.getLogger(ReplicationClient.class);

    private static final ValueLayout.OfInt INT = ValueLayout.JAVA_INT_UNALIGNED;
    private static final ValueLayout.OfLong LONG = ValueLayout.JAVA_LONG_UNALIGNED;
    private static final ValueLayout.OfDouble DOUBLE = ValueLayout.JAVA_DOUBLE_UNALIGNED;
    private static final ValueLayout.OfFloat FLOAT = ValueLayout.JAVA_FLOAT_UNALIGNED;
    private static final int SPAWN = 1, DESPAWN = 2, MOVE = 3, ABSOLUTE = 4, FIELD = 5;

    private final MemorySegment client;
    private final MemorySegment events = Arena.ofAuto().allocate(MasonReplication.MAX_RECORD, 8);
    /** Where the next value in {@link #events} is. */
    private long at;

    public ReplicationClient(ReplicationSchema schema) {
        client = schema.create((nativeSchema, scratch) ->
            (MemorySegment) MasonReplication.CLIENT_CREATE.invokeExact(nativeSchema));
        MasonReplication.CLEANER.register(this,
            new MasonReplication.Destroy(MasonReplication.CLIENT_DESTROY, client));
    }

    /**
     * Takes a packet in and tells {@code listener} what it changes.
     *
     * @return false when the packet was damaged: what could be read was used, and the server should be asked to send
     *     everything again ({@link ReplicationServer#resendTo})
     */
    public boolean receive(ReplicationPacket packet, Listener listener) {
        int result = ingest(packet.data());
        if (result != MasonReplication.ERR_DATA) check(result);
        update(listener);
        return result != MasonReplication.ERR_DATA;
    }

    private synchronized int ingest(byte[] data) {
        try {
            return (int) MasonReplication.INGEST.invokeExact(client, MemorySegment.ofArray(data), data.length);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Offers the entities that waited for {@code listener} to be ready. */
    public void update(Listener listener) {
        boolean refused = false;
        for (int bytes; (bytes = list(!refused && listener.ready())) > 0; ) {
            at = 0;
            while (at < bytes) refused |= !next(listener);
        }
    }

    private synchronized int list(boolean spawns) {
        try {
            return check((int) MasonReplication.EVENTS.invokeExact(client, spawns ? 1 : 0, events,
                MasonReplication.MAX_RECORD));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Hands on the next event; false when it was a spawn that was refused. */
    private boolean next(Listener listener) {
        int kind = readInt();
        int id = readInt();
        switch (kind) {
            case SPAWN -> {
                return spawn(id, listener);
            }
            case DESPAWN -> run(id, () -> listener.despawned(id));
            case MOVE, ABSOLUTE -> {
                double x = readDouble(), y = readDouble(), z = readDouble();
                float yaw = readFloat();
                run(id, () -> listener.moved(id, x, y, z, yaw, kind == ABSOLUTE));
            }
            case FIELD -> field(id, listener, true);
            default -> throw new IllegalStateException("unknown replication event " + kind);
        }
        return true;
    }

    private boolean spawn(int id, Listener listener) {
        int type = readInt();
        double x = readDouble(), y = readDouble(), z = readDouble();
        float yaw = readFloat();
        String data = readText();
        boolean[] accepted = {true}; // one that throws would throw again: it is not offered twice
        run(id, () -> accepted[0] = listener.spawned(id, type, x, y, z, yaw, data));
        for (int fields = readInt(); fields > 0; fields--) field(id, listener, accepted[0]);
        if (!accepted[0]) defer(id);
        return accepted[0];
    }

    private void field(int id, Listener listener, boolean tell) {
        int field = readInt();
        if (readInt() == 0) {
            long value = readLong();
            if (tell) run(id, () -> listener.integer(id, field, value));
        } else {
            String value = readText();
            if (tell) run(id, () -> listener.text(id, field, value));
        }
    }

    private static void run(int id, Runnable call) {
        try {
            call.run();
        } catch (RuntimeException e) {
            LOGGER.error("Applying an update to the copy of entity {} failed", id, e);
        }
    }

    private synchronized void defer(int id) {
        try {
            check((int) MasonReplication.DEFER.invokeExact(client, id));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Forgets everything: the session ended. The listener is not told. */
    public synchronized void clear() {
        try {
            check((int) MasonReplication.CLIENT_CLEAR.invokeExact(client));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Moves received so far for entities this client was never told of; many mean it lost track. */
    public synchronized long unknownMoves() {
        try {
            return (long) MasonReplication.UNKNOWN_MOVES.invokeExact(client);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private int readInt() {
        int v = events.get(INT, at);
        at += 4;
        return v;
    }

    private long readLong() {
        long v = events.get(LONG, at);
        at += 8;
        return v;
    }

    private double readDouble() {
        double v = events.get(DOUBLE, at);
        at += 8;
        return v;
    }

    private float readFloat() {
        float v = events.get(FLOAT, at);
        at += 4;
        return v;
    }

    private String readText() {
        byte[] utf8 = new byte[readInt()];
        MemorySegment.copy(events, ValueLayout.JAVA_BYTE, at, utf8, 0, utf8.length);
        at += utf8.length;
        return new String(utf8, StandardCharsets.UTF_8);
    }
}
