package com.openmason.engine.net;

import com.openmason.engine.cenda.CendaKernels;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.io.DataOutputStream;
import java.net.Socket;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.function.BooleanSupplier;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding of native networking: packets, events and options cross it unchanged. What it does is ctest {@code net}. Never on CI, like that. */
@Tag("data")
@Timeout(20)
class NetworkTest {

    record Text(int n, String text) implements Packet {}
    record Block(byte[] raw) implements Packet {}

    private static final PacketCodec<Text> TEXT = new PacketCodec<>() {
        @Override public void encode(PacketBuffer out, Text p) {
            out.writeInt(p.n());
            out.writeString(p.text(), 16);
        }
        @Override public Text decode(PacketBuffer in) {
            return new Text(in.readInt(), in.readString(16));
        }
    };
    private static final PacketCodec<Block> BLOCK = new PacketCodec<>() {
        @Override public void encode(PacketBuffer out, Block p) {
            out.writeBlob(PacketBuffer.of(p.raw()), 1 << 20);
        }
        @Override public Block decode(PacketBuffer in) {
            return new Block(in.readBlob(1 << 20).toByteArray());
        }
    };

    private final PacketRegistry registry = new PacketRegistry()
        .register(PacketDirection.SERVERBOUND, 1, Text.class, TEXT)
        .register(PacketDirection.CLIENTBOUND, 1, Text.class, TEXT)
        .register(PacketDirection.CLIENTBOUND, 200, Block.class, BLOCK);
    private NetworkServer server;
    private NetworkClient client;
    private final List<NetworkServer.Event> atServer = new ArrayList<>();
    private final List<NetworkClient.Event> atClient = new ArrayList<>();

    @BeforeEach
    void open() {
        assumeTrue(CendaKernels.isAvailable());
        server = new NetworkServer(registry, ServerLimits.DEFAULTS, Text.class);
        client = new NetworkClient(registry);
    }

    @AfterEach
    void close() {
        if (server == null) return;
        client.shutdown();
        server.shutdown();
    }

    @Test
    void packetsKeepTheirContentsOverTcp() throws Exception {
        server.start(null, NetAddress.tcp("127.0.0.1", 0));
        ClientConnection c = client.connect(NetAddress.tcp("localhost", server.tcpPort()));
        long before = System.nanoTime();
        assertTrue(c.send(new Text(-7, "h\u00e9llo \u20ac")));
        serverUntil(2);
        assertEquals(NetworkServer.Kind.CONNECT, atServer.get(0).kind());
        assertEquals(new Text(-7, "h\u00e9llo \u20ac"), atServer.get(1).packet());
        assertTrue(atServer.get(1).receivedNanos() >= before && atServer.get(1).receivedNanos() <= System.nanoTime());

        ServerConnection s = atServer.get(0).connection();
        assertFalse(s.isLocal());
        s.setPeerMethods(PacketBuffer.blobMethods());
        byte[] raw = new byte[100_000];
        Arrays.fill(raw, 500, 900, (byte) 3);
        server.beginBatch();
        s.send(new Block(raw));
        server.connections().broadcast(new Text(1, "all"));
        server.connections().broadcastExcept(s, new Text(2, "none"));
        server.endBatch();
        s.sendAndClose(new Text(3, "last"));
        clientUntil(5);
        assertArrayEquals(raw, ((Block) atClient.get(1).packet()).raw());
        assertEquals(List.of(new Text(1, "all"), new Text(3, "last")), List.of(atClient.get(2).packet(), atClient.get(3).packet()));
        assertEquals(NetworkClient.Kind.DISCONNECT, atClient.get(4).kind());
        assertFalse(c.isActive());
        NetStats stats = server.stats();
        assertTrue(stats.packetsIn() == 1 && stats.packetsOut() == 3 && stats.bytesOut() < 1000, stats.toString());
    }

    @Test
    void packetsInsideTheProcessAreTheSameObjects() throws Exception {
        server.start(NetAddress.local("network-test"), null);
        ClientConnection c = client.connect(NetAddress.local("network-test"));
        Text up = new Text(1, "longer than any codec here would take"), down = new Text(2, "x");
        c.send(up);
        server.drain(atServer::add);
        assertSame(up, atServer.get(1).packet());
        ServerConnection s = atServer.get(0).connection();
        assertTrue(s.isLocal() && s.isActive() && s.isWritable());
        server.connections().broadcast(down);
        client.drain(atClient::add);
        assertSame(down, atClient.get(1).packet());
        c.close();
        server.drain(atServer::add);
        assertEquals(NetworkServer.Kind.DISCONNECT, atServer.get(2).kind());
        assertSame(s, atServer.get(2).connection());
        assertFalse(s.send(down) || c.send(up));
        assertEquals(0, server.connections().size());
    }

    @Test
    void aMalformedPacketEndsTheConnection() throws Exception {
        server.start(null, NetAddress.tcp("127.0.0.1", 0));
        try (Socket socket = new Socket("127.0.0.1", server.tcpPort())) {
            DataOutputStream out = new DataOutputStream(socket.getOutputStream());
            for (int trailing : new int[] {0, 3, 0}) { // a whole one, one with bytes left over, and what comes after it
                out.writeInt(6 + trailing);
                out.write(new byte[] {1, 0, 0, 0, 9, 0});
                out.write(new byte[trailing]);
            }
            serverUntil(3);
            assertEquals(List.of(NetworkServer.Kind.CONNECT, NetworkServer.Kind.PACKET, NetworkServer.Kind.DISCONNECT),
                atServer.stream().map(NetworkServer.Event::kind).toList());
            assertTrue(atServer.get(2).reason().contains("3 unread byte(s) after packet Text"), atServer.get(2).reason());
        }
    }

    @Test
    void aFailingHandlerLosesOneEventAndABudgetLeavesTheRest() throws Exception {
        server.start(NetAddress.local("network-test"), null);
        ClientConnection c = client.connect(NetAddress.local("network-test"));
        server.drain(atServer::add);
        for (int i = 0; i < 5; i++) atServer.get(0).connection().send(new Text(i, ""));
        client.drain(atClient::add, 0);
        assertEquals(1, atClient.size());
        client.drain(e -> { throw new IllegalStateException("expected by the test"); }, 0);
        client.drain(atClient::add);
        assertEquals(List.of(1, 2, 3, 4), atClient.stream().skip(1).map(e -> ((Text) e.packet()).n()).toList());
        for (int i = 0; i < 3; i++) c.send(new Text(i, ""));
        server.drain(e -> c.send(new Text(9, "")), 2);
        server.drain(atServer::add);
        assertEquals(List.of(2, 9, 9), atServer.stream().skip(1).map(e -> ((Text) e.packet()).n()).toList());
        c.send(new Text(1, ""));
        client.drain(e -> { });
        server.drain(e -> server.shutdown()); // closed while it is read
        assertFalse(c.isActive());
    }

    @Test
    void failuresSayWhy() {
        assertTrue(assertThrows(NetException.class, () -> client.connect(NetAddress.local("nobody"))).getMessage().contains("nobody"));
        PacketBuffer b = new PacketBuffer();
        b.writeVarInt(1 << 30);
        assertThrows(PacketException.class, () -> b.readByteArray(1 << 20));
        assertThrows(PacketException.class, () -> new PacketBuffer().readLong());
        assertThrows(PacketException.class, () -> PacketBuffer.of(new byte[] {1, 5, 5, 1}).readBlob(100));
        assertThrows(PacketException.class, () -> new PacketBuffer().writeString("12345", 4));
        assertThrows(IllegalArgumentException.class, () -> registry.register(PacketDirection.CLIENTBOUND, 1, Text.class, TEXT));
    }

    private void serverUntil(int events) throws InterruptedException {
        until(() -> {
            server.drain(atServer::add);
            return atServer.size() >= events;
        });
    }

    private void clientUntil(int events) throws InterruptedException {
        until(() -> {
            client.drain(atClient::add);
            return atClient.size() >= events;
        });
    }

    private static void until(BooleanSupplier condition) throws InterruptedException {
        for (int i = 0; i < 5000 && !condition.getAsBoolean(); i++) Thread.sleep(1);
        assertTrue(condition.getAsBoolean());
    }
}
