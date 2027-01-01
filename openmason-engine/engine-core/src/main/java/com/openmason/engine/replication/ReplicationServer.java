package com.openmason.engine.replication;

import com.openmason.engine.abi.ReplicationAbi;
import com.openmason.engine.abi.ReplicationAbi.mrp_config;
import com.openmason.engine.replication.ReplicationSchema.Field;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.List;

import static com.openmason.engine.replication.MasonReplication.F32;
import static com.openmason.engine.replication.MasonReplication.F64;
import static com.openmason.engine.replication.MasonReplication.I32;
import static com.openmason.engine.replication.MasonReplication.check;

/**
 * Tells every viewer (player) about the entities around it ({@code mrp_server_*}, OpenMason #135): spawns and despawns
 * as they come into view and leave it, moves as small deltas, fields when they change.
 *
 * <p>Once per tick: {@link #viewer} for every player, {@link #states()} filled with every entity, {@link #tick},
 * {@link #flush}. Between ticks {@link #track}, {@link #untrack}, {@link #resetViewer}, {@link #resendTo} and
 * {@link #resendFields} say what happened; the {@code flush} after them sends it at once.
 *
 * <p><b>Threads.</b> Any thread, but a filled {@link States} and the call it is for belong together: hosts that use
 * several threads hold their own lock around such a pair. Freed once unreachable.
 */
public final class ReplicationServer {

    /**
     * @param cellSize     edge of the square interest cells, world units
     * @param exitMargin   how many cells beyond its range a viewer still keeps an entity
     * @param resyncTicks  every entity's absolute pose is sent at least this often
     * @param droppedTicks and at most this long after a move was lost
     * @param minMove      a smaller move on every axis is not sent
     * @param minYaw       nor a smaller turn, degrees
     */
    public record Settings(double cellSize, int exitMargin, int resyncTicks, int droppedTicks, float minMove,
                           float minYaw) {
    }

    /** What the server needs of its host while it sends. */
    public interface Host {
        /** What a copy of entity {@code id} is made from, besides its type and fields; at most 16384 bytes. */
        String spawnData(int id);

        /**
         * Sends to a viewer, in order.
         *
         * @param droppable whether the packet may be left out when the connection is backed up
         * @return whether it was sent
         */
        boolean send(int viewer, ReplicationPacket packet, boolean droppable);
    }

    private static final int ID_CAPACITY = 256;

    private final ReplicationSchema schema;
    private final MemorySegment server;
    private final Arena arena = Arena.ofAuto();
    private final MemorySegment packet = arena.allocate(MasonReplication.MAX_RECORD, 8);
    private final MemorySegment ids = arena.allocate(I32, ID_CAPACITY);
    private final States states = new States();

    public ReplicationServer(ReplicationSchema schema, Settings settings) {
        this.schema = schema;
        this.server = schema.create((nativeSchema, scratch) -> {
            MemorySegment config = scratch.allocate(32, 8);
            mrp_config.set_cell_size(config, settings.cellSize());
            mrp_config.set_exit_margin(config, settings.exitMargin());
            mrp_config.set_resync_ticks(config, settings.resyncTicks());
            mrp_config.set_dropped_ticks(config, settings.droppedTicks());
            mrp_config.set_min_move(config, settings.minMove());
            mrp_config.set_min_yaw(config, settings.minYaw());
            return ReplicationAbi.mrp_server_create(nativeSchema, config);
        });
        MasonReplication.CLEANER.register(this,
            new MasonReplication.Destroy(ReplicationAbi::mrp_server_destroy, server));
    }

    /** Entity states on their way to {@link #track} or {@link #tick}. */
    public final class States {
        private static final ValueLayout.OfInt INT = ValueLayout.JAVA_INT_UNALIGNED;
        private static final ValueLayout.OfLong LONG = ValueLayout.JAVA_LONG_UNALIGNED;
        private static final ValueLayout.OfDouble DOUBLE = ValueLayout.JAVA_DOUBLE_UNALIGNED;
        private static final ValueLayout.OfFloat FLOAT = ValueLayout.JAVA_FLOAT_UNALIGNED;

        private Arena memory = Arena.ofAuto();
        private MemorySegment buffer = memory.allocate(16384, 8);
        private long size;
        private List<Field> fields = List.of();
        private int field;

        private States() {
        }

        /** Begins an entity; its fields follow in schema order, all of them. */
        public States entity(int id, int type, double x, double y, double z, float yaw) {
            complete();
            fields = schema.fields(type);
            field = 0;
            reserve(36);
            buffer.set(INT, size, id);
            buffer.set(INT, size + 4, type);
            buffer.set(DOUBLE, size + 8, x);
            buffer.set(DOUBLE, size + 16, y);
            buffer.set(DOUBLE, size + 24, z);
            buffer.set(FLOAT, size + 32, yaw);
            size += 36;
            return this;
        }

        public States integer(long value) {
            next(false);
            reserve(8);
            buffer.set(LONG, size, value);
            size += 8;
            return this;
        }

        /** Null counts as empty. */
        public States text(String value) {
            next(true);
            String text = value != null ? value : "";
            int length = text.length();
            reserve(4 + (long) length);
            // Nearly always ASCII: written straight in.
            for (int i = 0; i < length; i++) {
                char c = text.charAt(i);
                if (c >= 0x80) {
                    byte[] utf8 = text.getBytes(StandardCharsets.UTF_8);
                    length = utf8.length;
                    reserve(4 + (long) length);
                    MemorySegment.copy(utf8, 0, buffer, ValueLayout.JAVA_BYTE, size + 4, length);
                    break;
                }
                buffer.set(ValueLayout.JAVA_BYTE, size + 4 + i, (byte) c);
            }
            if (length > MasonReplication.MAX_TEXT) {
                throw new IllegalArgumentException("a replicated text is " + length + " bytes, the most is "
                    + MasonReplication.MAX_TEXT);
            }
            buffer.set(INT, size, length);
            size += 4 + length;
            return this;
        }

        private void next(boolean text) {
            if (field >= fields.size() || fields.get(field).isText() != text) {
                throw new IllegalStateException("field " + field + " of the schema is not "
                    + (text ? "a text" : "an integer"));
            }
            field++;
        }

        private void complete() {
            if (field < fields.size()) throw new IllegalStateException("field " + field + " of the last entity is missing");
        }

        private void reserve(long more) {
            if (size + more <= buffer.byteSize()) return;
            Arena larger = Arena.ofAuto();
            MemorySegment grown = larger.allocate(Math.max(buffer.byteSize() * 2, size + more), 8);
            MemorySegment.copy(buffer, 0, grown, 0, size);
            memory = larger;
            buffer = grown;
        }

        private void clear() {
            size = 0;
            fields = List.of();
            field = 0;
        }
    }

    /** The states to fill for the next {@link #track} or {@link #tick}, empty. */
    public States states() {
        states.clear();
        return states;
    }

    /** Forgets every entity and viewer. */
    public synchronized void clear() {
        check(ReplicationAbi.mrp_server_clear(server));
    }

    /** Where a viewer looks from and how many cells far; a negative range = told nothing for now. */
    public synchronized void viewer(int viewer, double x, double z, int range) {
        check(ReplicationAbi.mrp_server_viewer(server, viewer, x, z, range));
    }

    /** The viewer's client starts empty: it is told everything in range. {@link #viewer} it first. */
    public synchronized void resetViewer(int viewer) {
        check(ReplicationAbi.mrp_server_viewer_reset(server, viewer));
    }

    /** The viewer's client lost track: it is told everything again and drops whatever is not part of that. */
    public synchronized void resendTo(int viewer) {
        check(ReplicationAbi.mrp_server_viewer_resend(server, viewer));
    }

    public synchronized void removeViewer(int viewer) {
        check(ReplicationAbi.mrp_server_viewer_remove(server, viewer));
    }

    /** The entities in {@link #states()} are new. Ones that are known already are left as they are. */
    public synchronized void track() {
        push(true);
    }

    /** One step of the world: {@link #states()} holds every entity that may have changed. */
    public synchronized void tick() {
        push(false);
    }

    private void push(boolean track) {
        states.complete();
        int bytes = Math.toIntExact(states.size);
        try {
            check(track ? ReplicationAbi.mrp_server_track(server, states.buffer, bytes)
                : ReplicationAbi.mrp_server_tick(server, states.buffer, bytes));
        } finally {
            states.clear();
        }
    }

    /** The entity is gone. */
    public synchronized void untrack(int id) {
        check(ReplicationAbi.mrp_server_untrack(server, id));
    }

    /** Tells one viewer a field's current value again, to undo what its client predicted. */
    public synchronized void resendField(int viewer, int id, int field) {
        check(ReplicationAbi.mrp_server_resend_fields(server, viewer, id, 1 << field));
    }

    /** Sends everything due. */
    public synchronized void flush(Host host) {
        for (int n; (n = check(ReplicationAbi.mrp_server_wanted(server, ids, ID_CAPACITY))) > 0; ) {
            for (int i = 0; i < n; i++) {
                spawnData(ids.getAtIndex(I32, i), host);
            }
        }
        int waiting = check(ReplicationAbi.mrp_server_emit(server));
        if (waiting == 0) return;
        int[] viewers = outgoing(waiting);
        for (int viewer : viewers) {
            while (take(viewer, false) instanceof ReplicationPacket p) host.send(viewer, p, false);
            boolean lost = false;
            while (take(viewer, true) instanceof ReplicationPacket p) lost |= !host.send(viewer, p, true);
            if (lost) check(ReplicationAbi.mrp_server_dropped(server, viewer));
        }
    }

    private void spawnData(int id, Host host) {
        String data = host.spawnData(id);
        byte[] utf8 = data != null ? data.getBytes(StandardCharsets.UTF_8) : new byte[0];
        if (utf8.length > MasonReplication.MAX_SPAWN) {
            throw new IllegalArgumentException("the spawn data of entity " + id + " is " + utf8.length
                + " bytes, the most is " + MasonReplication.MAX_SPAWN);
        }
        MemorySegment.copy(utf8, 0, packet, ValueLayout.JAVA_BYTE, 0, utf8.length);
        check(ReplicationAbi.mrp_server_spawn_data(server, id, packet, utf8.length));
    }

    private int[] outgoing(int count) {
        try (Arena scratch = Arena.ofConfined()) {
            MemorySegment out = scratch.allocate(I32, count);
            int n = check(ReplicationAbi.mrp_server_outgoing(server, out, count));
            return out.asSlice(0, 4L * Math.min(n, count)).toArray(I32);
        }
    }

    private ReplicationPacket take(int viewer, boolean droppable) {
        int n = check(ReplicationAbi.mrp_server_take(server, viewer, droppable ? 1 : 0, packet,
            MasonReplication.MAX_RECORD));
        return n == 0 ? null : new ReplicationPacket(packet.asSlice(0, n).toArray(ValueLayout.JAVA_BYTE));
    }
}
