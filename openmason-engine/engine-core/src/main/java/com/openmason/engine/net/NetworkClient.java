package com.openmason.engine.net;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.function.Consumer;

/** A client: connects to one server and gives what comes in to one thread, in order, when that thread asks ({@link #drain}). */
public final class NetworkClient {

    private static final Logger log = LoggerFactory.getLogger(NetworkClient.class);

    /** Largest frame a server may send. */
    private static final int MAX_FRAME_BYTES = 8 * 1024 * 1024;
    /** Packets that wait for the game at which nothing more is read, and at which it goes on. */
    private static final int READ_PAUSE_DEPTH = 8192, READ_RESUME_DEPTH = 2048;
    private static final int CONNECT_TIMEOUT_MILLIS = 5_000;

    public enum Kind { CONNECT, PACKET, DISCONNECT }

    /** Something that came in. {@code packet} belongs to PACKET, {@code reason} to DISCONNECT. */
    public record Event(Kind kind, Packet packet, String reason) {}

    private final NetHost host;
    private Consumer<Event> receiver;
    private boolean broken;
    private volatile ClientConnection connection;

    public NetworkClient(PacketRegistry registry) {
        host = new NetHost(registry, PacketDirection.CLIENTBOUND, null, MAX_FRAME_BYTES, -1, READ_PAUSE_DEPTH, READ_RESUME_DEPTH,
            new Inbound());
    }

    /** Connects, which may take seconds. Throws {@link NetException} with a reason to show when it cannot. */
    public ClientConnection connect(NetAddress address) {
        connection = new ClientConnection(host, host.connect(address, CONNECT_TIMEOUT_MILLIS));
        return connection;
    }

    public ClientConnection connection() {
        return connection;
    }

    /** Handles everything that came in. One thread at a time. */
    public void drain(Consumer<Event> receiver) {
        drain(receiver, Long.MAX_VALUE);
    }

    /**
     * Handles events for about {@code budgetNanos}, at least one; the others wait for the next call. So a backlog, after a stall,
     * is not handled in one frame.
     */
    public void drain(Consumer<Event> receiver, long budgetNanos) {
        this.receiver = receiver;
        host.drain(Integer.MAX_VALUE, budgetNanos);
    }

    public NetStats stats() {
        return host.stats();
    }

    public void shutdown() {
        ClientConnection c = connection;
        if (c != null) c.link.close();
        host.close();
    }

    private final class Inbound implements NetHost.Handler {
        @Override
        public void connected(long ignored, NetHost.Loans loans) {
            receiver.accept(new Event(Kind.CONNECT, null, null));
        }

        @Override
        public NetHost.Loans loansOf(long ignored) {
            return connection.link.loans();
        }

        @Override
        public boolean accepts(long ignored) {
            return !broken;
        }

        @Override
        public void packet(long ignored, Packet packet, long receivedNanos) {
            receiver.accept(new Event(Kind.PACKET, packet, null));
        }

        @Override
        public void malformed(long ignored, RuntimeException why) {
            broken = true;
            log.info("Leaving the server: malformed packet ({})", why.toString());
        }

        @Override
        public void disconnected(long ignored, String why) {
            receiver.accept(new Event(Kind.DISCONNECT, null, why));
        }
    }
}
