package com.openmason.engine.net;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.Predicate;

/** The connections of a server, and what goes to all of them. */
public final class ConnectionRegistry {

    private final Set<ServerConnection> connections = ConcurrentHashMap.newKeySet();
    private volatile Predicate<ServerConnection> broadcastFilter = c -> true;

    /** Which connections broadcasts reach: the game leaves out who has not joined yet. */
    public void setBroadcastFilter(Predicate<ServerConnection> filter) {
        broadcastFilter = filter;
    }

    void add(ServerConnection c) {
        connections.add(c);
    }

    void remove(ServerConnection c) {
        connections.remove(c);
    }

    public int size() {
        return connections.size();
    }

    /** A live view, safe to go through while it changes. */
    public Collection<ServerConnection> all() {
        return connections;
    }

    public void broadcast(Packet packet, boolean droppable) {
        broadcastExcept(null, packet, droppable);
    }

    public void broadcast(Packet packet) {
        broadcast(packet, false);
    }

    public void broadcastExcept(ServerConnection except, Packet packet, boolean droppable) {
        Predicate<ServerConnection> filter = broadcastFilter;
        List<ServerConnection> to = new ArrayList<>(connections.size());
        for (ServerConnection c : connections) {
            if (c != except && filter.test(c)) to.add(c);
        }
        NetHost.send(to, packet, droppable ? MasonNet.DROPPABLE : 0);
    }

    public void broadcastExcept(ServerConnection except, Packet packet) {
        broadcastExcept(except, packet, false);
    }
}
