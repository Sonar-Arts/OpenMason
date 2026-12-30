package com.openmason.engine.net;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

import static com.openmason.engine.net.MasonNet.check;
import static com.openmason.engine.net.MasonNet.rethrow;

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
                o.set(MasonNet.I32, 0, limits.maxConnections());
                o.set(MasonNet.I32, 4, limits.maxConnectionsPerAddress());
                o.set(MasonNet.I64, 16, limits.admissionTimeoutMillis());
                o.set(MasonNet.I64, 24, limits.readIdleTimeoutSeconds() * 1000L);
                o.set(MasonNet.I64, 32, limits.maxOutboundBytes());
                o.set(ValueLayout.JAVA_DOUBLE, 40, limits.packetsPerSecond());
                o.set(ValueLayout.JAVA_DOUBLE, 48, limits.packetBurst());
                o.set(ValueLayout.JAVA_DOUBLE, 56, limits.bytesPerSecond());
                o.set(ValueLayout.JAVA_DOUBLE, 64, limits.byteBurst());
            }
            o.set(MasonNet.I32, 8, admissionPacket);
            o.set(MasonNet.I32, 12, maxFrame);
            o.set(MasonNet.I32, 72, pauseDepth);
            o.set(MasonNet.I32, 76, resumeDepth);
            host = check((long) MasonNet.CREATE.invokeExact(o));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    void close() {
        closed = true;
        try {
            MasonNet.CLOSE.invokeExact(host);
        } catch (Throwable t) {
            throw rethrow(t);
        }
        if (!draining && next < count) release(); // the rest of a batch nobody will ask for
    }

    int listen(NetAddress address) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = address.name().isEmpty() ? MemorySegment.NULL : arena.allocateFrom(address.name());
            return address.isLocal() ? (int) check((int) MasonNet.LISTEN_LOCAL.invokeExact(host, name))
                : (int) check((int) MasonNet.LISTEN_TCP.invokeExact(host, name, address.port()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    Link connect(NetAddress address, int timeoutMillis) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = arena.allocateFrom(address.name());
            if (!address.isLocal()) {
                return new Link(check((long) MasonNet.CONNECT_TCP.invokeExact(host, name, address.port(), timeoutMillis)), null);
            }
            Loans loans = new Loans();
            Loans.CONNECTING.put(loans.tag, loans);
            long connection = (long) MasonNet.CONNECT_LOCAL.invokeExact(host, name, loans.tag);
            if (connection < 0) Loans.CONNECTING.remove(loans.tag);
            return new Link(check(connection), loans);
        } catch (Throwable t) {
            throw rethrow(t);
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
        try {
            if (blobAt >= 0) {
                return (int) MasonNet.SEND_BLOB.invokeExact(host, writer.ids, count, registry.idOf(outbound, packet.getClass()), body,
                    (int) body.byteSize(), blobAt, writer.body.peerMethods(), flags);
            }
            return (int) MasonNet.SEND.invokeExact(host, writer.ids, count, packet == null ? 0 : registry.idOf(outbound, packet.getClass()),
                body, (int) body.byteSize(), flags);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** What a connection gets before it is closed for sending too fast. */
    void setKick(Packet packet) {
        PacketBuffer body = new PacketBuffer();
        registry.encode(outbound, packet, body);
        try {
            check((int) MasonNet.SET_KICK.invokeExact(host, registry.idOf(outbound, packet.getClass()), body.unread(), body.readableBytes()));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    void batch(MethodHandle step) {
        try {
            step.invokeExact(host);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    int state(long connection) {
        try {
            return (int) MasonNet.STATE.invokeExact(host, connection);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    void disconnect(long connection, String why) {
        try (Arena arena = Arena.ofConfined()) {
            MasonNet.DISCONNECT.invokeExact(host, connection, arena.allocateFrom(why));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    NetStats stats() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(MasonNet.STATS_BYTES, 8);
            if ((int) MasonNet.GET_STATS.invokeExact(host, s) < 0) return new NetStats(0, 0, 0, 0, 0);
            return new NetStats(s.get(MasonNet.I64, 0), s.get(MasonNet.I64, 8), s.get(MasonNet.I64, 16), s.get(MasonNet.I64, 24),
                s.get(MasonNet.I64, 32));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    // ---- in

    /** Events that wait to be handled. */
    int waiting() {
        try {
            return count - next + (int) MasonNet.WAITING.invokeExact(host);
        } catch (Throwable t) {
            throw rethrow(t);
        }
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
                    log.error("Error handling an event of connection {}", events.get(MasonNet.I64, (long) event * MasonNet.EVENT_BYTES), e);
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
        try {
            receivedAt = System.nanoTime();
            next = 0;
            count = (int) MasonNet.RECEIVE.invokeExact(host, most, batch);
            if (count == 0) return false;
            events = batch.get(MasonNet.ADDR, 0).reinterpret((long) count * MasonNet.EVENT_BYTES);
            bytes = batch.get(MasonNet.ADDR, 8).reinterpret(batch.get(MasonNet.I64, 16));
            return true;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private void release() {
        next = count = 0;
        try {
            MasonNet.RELEASE.invokeExact(host);
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    private void handle(int event) {
        long e = (long) event * MasonNet.EVENT_BYTES;
        long connection = events.get(MasonNet.I64, e);
        int packet = events.get(MasonNet.I32, e + 32), flags = events.get(MasonNet.I32, e + 36);
        boolean local = (flags & MasonNet.LOCAL) != 0;
        reader.view(bytes, events.get(MasonNet.I64, e + 16), events.get(MasonNet.I32, e + 24));
        switch (events.get(MasonNet.I32, e + 28)) {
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
                handler.packet(connection, p, receivedAt - events.get(MasonNet.I64, e + 8));
            }
            case MasonNet.DISCONNECTED -> handler.disconnected(connection, text());
            default -> log.info(text());
        }
    }

    private String text() {
        return new String(reader.toByteArray(), StandardCharsets.UTF_8);
    }
}
