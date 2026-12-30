package com.openmason.engine.net;

import java.util.Collections;
import java.util.HashMap;
import java.util.Map;
import java.util.TreeMap;

/**
 * The packets of a protocol: number and codec of each type, for each direction. Filled once at startup, only read after that.
 */
public final class PacketRegistry {

    private record Entry<T extends Packet>(int id, Class<T> type, PacketCodec<T> codec) {
        void encode(PacketBuffer out, Packet packet) {
            codec.encode(out, type.cast(packet));
        }
    }

    private final Map<Integer, Entry<?>>[] byId = maps();
    private final Map<Class<?>, Entry<?>>[] byType = maps();

    @SuppressWarnings("unchecked")
    private static <K> Map<K, Entry<?>>[] maps() {
        return new Map[] {new HashMap<>(), new HashMap<>()};
    }

    /** Throws when the number or the type is taken in that direction. */
    public <T extends Packet> PacketRegistry register(PacketDirection direction, int id, Class<T> type, PacketCodec<T> codec) {
        Entry<T> entry = new Entry<>(id, type, codec);
        if (byId[direction.ordinal()].putIfAbsent(id, entry) != null) {
            throw new IllegalArgumentException("Duplicate packet id " + id + " for " + direction);
        }
        if (byType[direction.ordinal()].putIfAbsent(type, entry) != null) {
            throw new IllegalArgumentException("Duplicate packet type " + type.getName() + " for " + direction);
        }
        return this;
    }

    /** Every type of a direction by its number (a snapshot; for tests and tools). */
    public Map<Integer, Class<?>> registeredTypes(PacketDirection direction) {
        Map<Integer, Class<?>> out = new TreeMap<>();
        byId[direction.ordinal()].forEach((id, entry) -> out.put(id, entry.type()));
        return Collections.unmodifiableMap(out);
    }

    public int idOf(PacketDirection direction, Class<?> type) {
        return entry(direction, type).id();
    }

    /** Writes the body of {@code packet}. */
    public void encode(PacketDirection direction, Packet packet, PacketBuffer out) {
        entry(direction, packet.getClass()).encode(out, packet);
    }

    /** Reads the body of packet {@code id}, which has to be all of {@code in}. */
    public Packet decode(PacketDirection direction, int id, PacketBuffer in) {
        Entry<?> entry = byId[direction.ordinal()].get(id);
        if (entry == null) throw new PacketException("Unknown packet id " + id + " for " + direction);
        Packet packet = entry.codec().decode(in);
        if (in.isReadable()) {
            throw new PacketException(in.readableBytes() + " unread byte(s) after packet " + entry.type().getSimpleName()
                + " (id " + id + ")");
        }
        return packet;
    }

    private Entry<?> entry(PacketDirection direction, Class<?> type) {
        Entry<?> entry = byType[direction.ordinal()].get(type);
        if (entry == null) throw new IllegalArgumentException("Unregistered packet " + type.getName() + " for " + direction);
        return entry;
    }
}
