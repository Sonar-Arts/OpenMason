package com.openmason.engine.net;

import com.openmason.engine.abi.NetAbi;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.HashMap;
import java.util.Map;
import java.util.function.Consumer;

/**
 * A server: takes connections over TCP and from inside this process, and gives everything that comes in to one thread, in
 * order, when that thread asks ({@link #drain}). Sockets, frames, queues and {@link ServerLimits} are native ({@code mason/net.h}).
 */
public final class NetworkServer {

    private static final Logger log = LoggerFactory.getLogger(NetworkServer.class);

    public enum Kind { CONNECT, PACKET, DISCONNECT }

    /**
     * Something that came in. {@code packet} belongs to PACKET, {@code reason} to DISCONNECT. {@code receivedNanos} is the
     * {@link System#nanoTime} at which it arrived, however late it is drained.
     */
    public record Event(Kind kind, ServerConnection connection, Packet packet, String reason, long receivedNanos) {}

    /** The connections in the order they came, for the draining thread. */
    private final Map<Long, ServerConnection> byId = new HashMap<>();
    private final ConnectionRegistry connections = new ConnectionRegistry();
    private final NetHost host;
    private Consumer<Event> receiver;
    private volatile int tcpPort = -1;

    /**
     * @param admission the packet a TCP connection has to send first, within {@link ServerLimits#admissionTimeoutMillis} (the
     *                  game's handshake); what it sends before is dropped. Null = any.
     */
    public NetworkServer(PacketRegistry registry, ServerLimits limits, Class<? extends Packet> admission) {
        host = new NetHost(registry, PacketDirection.SERVERBOUND, limits, limits.maxInboundFrameBytes(),
            admission == null ? -1 : registry.idOf(PacketDirection.SERVERBOUND, admission),
            limits.readPauseDepth(), limits.readResumeDepth(), new Inbound());
    }

    /** What a connection is told before it is closed for sending too fast. Without one it is just closed. */
    public void setKickPacket(Packet packet) {
        host.setKick(packet);
    }

    /**
     * Listens, on each address that is not null. Throws {@link NetException} when it cannot, and InterruptedException when this
     * thread was told to give up.
     */
    public void start(NetAddress local, NetAddress tcp) throws InterruptedException {
        if (Thread.interrupted()) throw new InterruptedException();
        if (local != null) host.listen(local);
        if (tcp != null) tcpPort = host.listen(tcp);
    }

    /** The port it listens on, also when it was started with port 0; -1 = not over TCP. */
    public int tcpPort() {
        return tcpPort;
    }

    public ConnectionRegistry connections() {
        return connections;
    }

    /** Handles what is there now, not what arrives meanwhile, and at most {@code most} events. One thread at a time. */
    public void drain(Consumer<Event> receiver, int most) {
        this.receiver = receiver;
        host.drain(Math.min(most, host.waiting()), Long.MAX_VALUE);
    }

    public void drain(Consumer<Event> receiver) {
        drain(receiver, Integer.MAX_VALUE);
    }

    /**
     * From here on this thread's packets wait for {@link #flushBatch} or {@link #endBatch}, so that a tick is one write per
     * connection. Packets of other threads go out at once.
     */
    public void beginBatch() {
        host.batch(NetAbi::mnt_batch_begin);
    }

    public void flushBatch() {
        host.batch(NetAbi::mnt_batch_flush);
    }

    public void endBatch() {
        host.batch(NetAbi::mnt_batch_end);
    }

    public NetStats stats() {
        return host.stats();
    }

    /** Closes everything; what was sent before still goes out. */
    public void shutdown() {
        host.close();
    }

    private final class Inbound implements NetHost.Handler {
        @Override
        public void connected(long connection, NetHost.Loans loans) {
            ServerConnection c = new ServerConnection(host, connection, loans);
            byId.put(connection, c);
            connections.add(c);
            receiver.accept(new Event(Kind.CONNECT, c, null, null, System.nanoTime()));
        }

        @Override
        public NetHost.Loans loansOf(long connection) {
            return byId.get(connection).loans;
        }

        @Override
        public boolean accepts(long connection) {
            return !byId.get(connection).broken;
        }

        @Override
        public void packet(long connection, Packet packet, long receivedNanos) {
            receiver.accept(new Event(Kind.PACKET, byId.get(connection), packet, null, receivedNanos));
        }

        @Override
        public void malformed(long connection, RuntimeException why) {
            byId.get(connection).broken = true;
            log.info("Closing connection {}: malformed packet ({})", connection, why.toString());
        }

        @Override
        public void disconnected(long connection, String why) {
            ServerConnection c = byId.remove(connection);
            connections.remove(c);
            receiver.accept(new Event(Kind.DISCONNECT, c, null, why, System.nanoTime()));
        }
    }
}
