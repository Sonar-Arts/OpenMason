package com.openmason.engine.net;

/** A client's connection to its server. Sending and closing work from any thread. */
public final class ClientConnection {

    private final NetHost host;
    final NetHost.Link link;

    ClientConnection(NetHost host, NetHost.Link link) {
        this.host = host;
        this.link = link;
    }

    public boolean isActive() {
        return host.state(link.connection()) != 0;
    }

    /**
     * Sends a packet. A {@code droppable} one is skipped while much waits to be sent.
     *
     * @return false when it was skipped or the connection is closed
     */
    public boolean send(Packet packet, boolean droppable) {
        return host.send(link.connection(), link.loans(), 0, packet, droppable ? MasonNet.DROPPABLE : 0);
    }

    public boolean send(Packet packet) {
        return send(packet, false);
    }

    public void close() {
        host.disconnect(link.connection(), "Closed by the client");
    }
}
