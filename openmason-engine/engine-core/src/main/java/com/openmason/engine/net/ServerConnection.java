package com.openmason.engine.net;

/**
 * A server's connection to one client, with what the game attaches to it (typically its player). Sending and closing work from
 * any thread; nothing happens on a connection that is closed.
 */
public final class ServerConnection {

    final NetHost host;
    final long id;
    /** In this process: the packets on their way, which are not encoded. Null over TCP. */
    final NetHost.Loans loans;
    private volatile int peerMethods;
    private volatile Object attachment;
    /** It sent something malformed: what it sent after that counts no more. */
    boolean broken;

    ServerConnection(NetHost host, long id, NetHost.Loans loans) {
        this.host = host;
        this.id = id;
        this.loans = loans;
    }

    /** True for a client in this process: the host's own. */
    public boolean isLocal() {
        return loans != null;
    }

    public boolean isActive() {
        return host.state(id) != 0;
    }

    /** False while much waits to be sent: droppable packets are skipped then. */
    public boolean isWritable() {
        return (host.state(id) & MasonNet.WRITABLE) != 0;
    }

    /**
     * Sends a packet. A {@code droppable} one is skipped while the connection is not writable: for traffic that the next tick
     * makes good anyway. A connection with more waiting than {@link ServerLimits#maxOutboundBytes} is closed.
     *
     * @return false when it was skipped or the connection is closed
     */
    public boolean send(Packet packet, boolean droppable) {
        return send(packet, droppable ? MasonNet.DROPPABLE : 0);
    }

    public boolean send(Packet packet) {
        return send(packet, 0);
    }

    /** Sends a last packet and closes once it is out, or after two seconds when the client does not read. */
    public void sendAndClose(Packet packet) {
        send(packet, MasonNet.LAST);
    }

    boolean send(Packet packet, int flags) {
        return host.send(id, loans, peerMethods, packet, flags);
    }

    /** Compress for this client from now on, with the methods its handshake named ({@link PacketBuffer#blobMethods}). */
    public void setPeerMethods(int methods) {
        peerMethods = methods;
    }

    int peerMethods() {
        return peerMethods;
    }

    public void close() {
        host.disconnect(id, "Closed by the server");
    }

    @SuppressWarnings("unchecked")
    public <T> T attachment() {
        return (T) attachment;
    }

    public void setAttachment(Object attachment) {
        this.attachment = attachment;
    }

    @Override
    public String toString() {
        return "ServerConnection[" + id + "]";
    }
}
