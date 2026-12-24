package com.openmason.engine.replication;

import com.openmason.engine.net.protocol.ByteBufIO;
import com.openmason.engine.net.protocol.Packet;
import com.openmason.engine.net.protocol.PacketCodec;
import io.netty.buffer.ByteBuf;

/**
 * Server to client: some entity updates, written by {@link ReplicationServer} and read by {@link ReplicationClient}. The
 * host registers it in its packet registry. {@code data} must not be changed.
 */
public record ReplicationPacket(byte[] data) implements Packet {

    public static final PacketCodec<ReplicationPacket> CODEC = new PacketCodec<>() {
        @Override
        public void encode(ByteBuf out, ReplicationPacket p) {
            ByteBufIO.writeByteArray(out, p.data(), MasonReplication.MAX_RECORD);
        }

        @Override
        public ReplicationPacket decode(ByteBuf in) {
            return new ReplicationPacket(ByteBufIO.readByteArray(in, MasonReplication.MAX_RECORD));
        }
    };
}
