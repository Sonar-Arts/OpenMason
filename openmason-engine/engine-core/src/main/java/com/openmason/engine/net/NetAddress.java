package com.openmason.engine.net;

/**
 * Where a server listens and a client connects: a name inside this process, or a host and port.
 *
 * @param name the name in this process, or the host ("" = every address of this machine, to listen on)
 * @param port 0 = any free one, to listen on; -1 for one inside this process
 */
public record NetAddress(boolean isLocal, String name, int port) {

    public static NetAddress local(String name) {
        return new NetAddress(true, name, -1);
    }

    public static NetAddress tcp(String host, int port) {
        return new NetAddress(false, host, port);
    }

    /** Listen on every address of this machine. */
    public static NetAddress tcpBind(int port) {
        return new NetAddress(false, "", port);
    }

    @Override
    public String toString() {
        return isLocal ? "LOCAL:" + name : "TCP:" + name + ":" + port;
    }
}
