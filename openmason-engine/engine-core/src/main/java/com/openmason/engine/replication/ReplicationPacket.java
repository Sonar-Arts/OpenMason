package com.openmason.engine.replication;

import com.openmason.engine.net.PacketBuffer;
import com.openmason.engine.net.Packet;
import com.openmason.engine.net.PacketCodec;

/**
 * Server to client: some entity updates, written by {@link ReplicationServer} and read by {@link ReplicationClient}. The
 * host registers it in its packet registry. {@code data} must not be changed.
 */
public record ReplicationPacket(byte[] data) implements Packet {

    public static final PacketCodec<ReplicationPacket> CODEC = new PacketCodec<>() {
        @Override
        public void encode(PacketBuffer out, ReplicationPacket p) {
            out.writeByteArray(p.data(), MasonReplication.MAX_RECORD);
        }

        @Override
        public ReplicationPacket decode(PacketBuffer in) {
            return new ReplicationPacket(in.readByteArray(MasonReplication.MAX_RECORD));
        }
    };
}
