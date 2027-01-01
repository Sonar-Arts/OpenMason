package com.openmason.engine.net;

import com.openmason.engine.abi.NetAbi;
import com.openmason.engine.abi.NetAbi.mnt_batch;
import com.openmason.engine.abi.NetAbi.mnt_event;
import com.openmason.engine.abi.NetAbi.mnt_options;
import com.openmason.engine.abi.NetAbi.mnt_stats;
import java.util.function.LongConsumer;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

import static com.openmason.engine.net.MasonNet.check;

/** A native host ({@code mnt_open}) and the packets that go through it. */
final class NetHost {

    private static final Logger log = LoggerFactory.getLogger(NetHost.class);

    /**
     * Packets on their way between two hosts of this process: nothing is encoded there, what the native side carries is the
     * number of an object kept here. Both ends of a connection hold it.
     */
    static final class Loans {
        private static final AtomicInteger TAGS = new AtomicInteger();
        private static final Map<Integer, Loans> CONNECTING = new ConcurrentHashMap<>();
        private final int tag = TAGS.incrementAndGet();
        private final AtomicLong next = new AtomicLong();
        private final Map<Long, Packet> packets = new ConcurrentHashMap<>();
    }

    /** What a thread encodes with. */
    private static final class Writer {
        private static final ThreadLocal<Writer> OF_THREAD = ThreadLocal.withInitial(Writer::new);
        final PacketBuffer body = new PacketBuffer(4096);
        MemorySegment ids = Arena.ofAuto().allocate(MasonNet.I64, 16);

        MemorySegment ids(int count) {
            if (ids.byteSize() < count * 8L) ids = Arena.ofAuto().allocate(MasonNet.I64, count * 2L);
            return ids;
        }
    }

    record Link(long connection, Loans loans) {
        /** Forgets it for the other end, which may never have asked. */
        void close() {
            if (loans != null) Loans.CONNECTING.remove(loans.tag);
        }
    }

    interface Handler {
        /** {@code loans} = null over TCP, and for a client, which has them from {@link #connect}. */
        void connected(long connection, Loans loans);

        Loans loansOf(long connection);

        /** False: its packets are dropped. */
        boolean accepts(long connection);

        void packet(long connection, Packet packet, long receivedNanos);

        void malformed(long connection, RuntimeException why);

        void disconnected(long connection, String why);
    }

    private final PacketRegistry registry;
    private final PacketDirection inbound, outbound;
    private final Handler handler;
    private final long host;

    private final MemorySegment batch = Arena.ofAuto().allocate(MasonNet.BATCH_BYTES, 8);
    private final PacketBuffer reader = new PacketBuffer(16);
    private MemorySegment events, bytes;
    private int count, next;
    private long receivedAt;
    private boolean draining;
    private volatile boolean closed;

    NetHost(PacketRegistry registry, PacketDirection inbound, ServerLimits limits, int maxFrame, int admissionPacket,
            int pauseDepth, int resumeDepth, Handler handler) {
        MasonNet.require();
        this.registry = registry;
        this.inbound = inbound;
        this.outbound = inbound == PacketDirection.SERVERBOUND ? PacketDirection.CLIENTBOUND : PacketDirection.SERVERBOUND;
        this.handler = handler;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment o = arena.allocate(MasonNet.OPTIONS_BYTES, 8);
            if (limits != null) {
                mnt_options.set_max_connections(o, limits.maxConnections());
                mnt_options.set_max_per_address(o, limits.maxConnectionsPerAddress());
                mnt_options.set_admission_millis(o, limits.admissionTimeoutMillis());
                mnt_options.set_idle_millis(o, limits.readIdleTimeoutSeconds() * 1000L);
                mnt_options.set_max_outbound(o, limits.maxOutboundBytes());
                mnt_options.set_packets_per_second(o, limits.packetsPerSecond());
                mnt_options.set_packet_burst(o, limits.packetBurst());
                mnt_options.set_bytes_per_second(o, limits.bytesPerSecond());
                mnt_options.set_byte_burst(o, limits.byteBurst());
            }
            mnt_options.set_admission_packet(o, admissionPacket);
            mnt_options.set_max_frame(o, maxFrame);
            mnt_options.set_pause_depth(o, pauseDepth);
            mnt_options.set_resume_depth(o, resumeDepth);
            host = check(NetAbi.mnt_open(o));
        }
    }

    void close() {
        closed = true;
        NetAbi.mnt_close(host);
        if (!draining && next < count) release(); // the rest of a batch nobody will ask for
    }

    int listen(NetAddress address) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = address.name().isEmpty() ? MemorySegment.NULL : arena.allocateFrom(address.name());
            return address.isLocal() ? (int) check(NetAbi.mnt_listen_local(host, name))
                : (int) check(NetAbi.mnt_listen_tcp(host, name, address.port()));
        }
    }

    Link connect(NetAddress address, int timeoutMillis) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = arena.allocateFrom(address.name());
            if (!address.isLocal()) {
                return new Link(check(NetAbi.mnt_connect_tcp(host, name, address.port(), timeoutMillis)), null);
            }
            Loans loans = new Loans();
            Loans.CONNECTING.put(loans.tag, loans);
            long connection = NetAbi.mnt_connect_local(host, name, loans.tag);
            if (connection < 0) Loans.CONNECTING.remove(loans.tag);
            return new Link(check(connection), loans);
        }
    }

    // ---- out

    /** Sends to one connection. False when it is closed, or too busy for a droppable packet. */
    boolean send(long connection, Loans loans, int peerMethods, Packet packet, int flags) {
        int state = state(connection);
        if ((state & MasonNet.OPEN) == 0 || (flags & MasonNet.DROPPABLE) != 0 && (state & MasonNet.WRITABLE) == 0) return false;
        Writer writer = Writer.OF_THREAD.get();
        writer.ids.set(MasonNet.I64, 0, connection);
        if (loans == null) return encode(writer.body, peerMethods, packet) && send(writer, 1, packet, flags) > 0;
        long number = loans.next.getAndIncrement();
        loans.packets.put(number, packet);
        writer.body.clear().writeLong(number);
        boolean sent = send(writer, 1, null, flags) > 0;
        if (!sent) loans.packets.remove(number);
        return sent;
    }

    /** Sends to many, encoding once for all that read the same. */
    static void send(List<ServerConnection> to, Packet packet, int flags) {
        List<ServerConnection> left = to;
        while (!left.isEmpty()) {
            ServerConnection first = left.getFirst();
            NetHost host = first.host;
            if (left.size() == 1 || first.loans != null) {
                first.send(packet, flags);
                left = left.subList(1, left.size());
                continue;
            }
            Writer writer = Writer.OF_THREAD.get();
            List<ServerConnection> others = new ArrayList<>();
            MemorySegment ids = writer.ids(left.size());
            int count = 0;
            for (ServerConnection c : left) {
                if (c.loans == null && c.peerMethods() == first.peerMethods() && c.host == host) {
                    ids.setAtIndex(MasonNet.I64, count++, c.id);
                } else {
                    others.add(c);
                }
            }
            if (host.encode(writer.body, first.peerMethods(), packet)) host.send(writer, count, packet, flags);
            left = others;
        }
    }

    private boolean encode(PacketBuffer body, int peerMethods, Packet packet) {
        try {
            registry.encode(outbound, packet, body.clear().setPeerMethods(peerMethods).keepBlobRaw());
            return true;
        } catch (RuntimeException e) {
            log.error("Not sent, cannot be encoded: {}", packet.getClass().getSimpleName(), e);
            return false;
        }
    }

    /** {@code packet} = null: the body is the number of a loan. */
    private int send(Writer writer, int count, Packet packet, int flags) {
        int blobAt = packet == null ? -1 : writer.body.rawBlobAt();
        MemorySegment body = writer.body.unread();
        if (blobAt >= 0) {
            return NetAbi.mnt_send_blob(host, writer.ids, count, registry.idOf(outbound, packet.getClass()), body,
                (int) body.byteSize(), blobAt, writer.body.peerMethods(), flags);
        }
        return NetAbi.mnt_send(host, writer.ids, count, packet == null ? 0 : registry.idOf(outbound, packet.getClass()),
            body, (int) body.byteSize(), flags);
    }

    /** What a connection gets before it is closed for sending too fast. */
    void setKick(Packet packet) {
        PacketBuffer body = new PacketBuffer();
        registry.encode(outbound, packet, body);
        check(NetAbi.mnt_set_kick(host, registry.idOf(outbound, packet.getClass()), body.unread(), body.readableBytes()));
    }

    void batch(LongConsumer step) {
        step.accept(host);
    }

    int state(long connection) {
        return NetAbi.mnt_state(host, connection);
    }

    void disconnect(long connection, String why) {
        try (Arena arena = Arena.ofConfined()) {
            NetAbi.mnt_disconnect(host, connection, arena.allocateFrom(why));
        }
    }

    NetStats stats() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(MasonNet.STATS_BYTES, 8);
            if (NetAbi.mnt_get_stats(host, s) < 0) return new NetStats(0, 0, 0, 0, 0);
            return new NetStats(mnt_stats.get_packets_in(s), mnt_stats.get_bytes_in(s), mnt_stats.get_packets_out(s), mnt_stats.get_bytes_out(s),
                mnt_stats.get_writes(s));
        }
    }

    // ---- in

    /** Events that wait to be handled. */
    int waiting() {
        return count - next + NetAbi.mnt_waiting(host);
    }

    /**
     * Handles up to {@code most} events for about {@code budgetNanos}; at least one if there is any.
     * What is left waits for the next call.
     */
    void drain(int most, long budgetNanos) {
        long start = System.nanoTime();
        draining = true;
        try {
            for (int left = most; left > 0; left--) {
                if (next == count && !receive(Math.min(left, 256))) return;
                int event = next++;
                try {
                    handle(event);
                } catch (RuntimeException e) {
                    log.error("Error handling an event of connection {}", mnt_event.get_connection(events, (long) event * mnt_event.BYTES), e);
                }
                if (next == count) release();
                if (System.nanoTime() - start >= budgetNanos) return;
            }
        } finally {
            draining = false;
            if (closed && next < count) release();
        }
    }

    private boolean receive(int most) {
        receivedAt = System.nanoTime();
        next = 0;
        count = NetAbi.mnt_receive(host, most, batch);
        if (count == 0) return false;
        events = mnt_batch.get_events(batch).reinterpret((long) count * MasonNet.EVENT_BYTES);
        bytes = mnt_batch.get_bytes(batch).reinterpret(mnt_batch.get_byte_count(batch));
        return true;
    }

    private void release() {
        next = count = 0;
        NetAbi.mnt_release(host);
    }

    private void handle(int event) {
        long e = (long) event * MasonNet.EVENT_BYTES;
        long connection = mnt_event.get_connection(events, e);
        int packet = mnt_event.get_packet(events, e), flags = mnt_event.get_flags(events, e);
        boolean local = (flags & MasonNet.LOCAL) != 0;
        reader.view(bytes, mnt_event.get_offset(events, e), mnt_event.get_length(events, e));
        switch (mnt_event.get_kind(events, e)) {
            case MasonNet.CONNECTED -> handler.connected(connection,
                local && inbound == PacketDirection.SERVERBOUND ? Loans.CONNECTING.remove(packet) : null);
            case MasonNet.PACKET -> {
                if (!handler.accepts(connection)) return;
                Packet p;
                if (local) {
                    p = handler.loansOf(connection).packets.remove(reader.readLong());
                } else {
                    try {
                        p = registry.decode(inbound, packet, reader);
                    } catch (RuntimeException malformed) {
                        handler.malformed(connection, malformed);
                        disconnect(connection, "Malformed packet: " + malformed.getMessage());
                        return;
                    }
                }
                handler.packet(connection, p, receivedAt - mnt_event.get_age_nanos(events, e));
            }
            case MasonNet.DISCONNECTED -> handler.disconnected(connection, text());
            default -> log.info(text());
        }
    }

    private String text() {
        return new String(reader.toByteArray(), StandardCharsets.UTF_8);
    }
}
