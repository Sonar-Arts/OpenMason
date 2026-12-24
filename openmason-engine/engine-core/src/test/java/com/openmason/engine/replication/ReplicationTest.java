package com.openmason.engine.replication;

import com.openmason.engine.net.client.ClientInboundQueue;
import com.openmason.engine.net.client.NetworkClient;
import com.openmason.engine.net.protocol.PacketDirection;
import com.openmason.engine.net.protocol.PacketRegistry;
import com.openmason.engine.net.protocol.ProtocolPhase;
import com.openmason.engine.net.server.NetworkServer;
import com.openmason.engine.net.server.ServerConnection;
import com.openmason.engine.net.transport.NetAddress;
import com.openmason.engine.replication.ReplicationSchema.Field;
import org.junit.jupiter.api.Test;

import java.net.InetSocketAddress;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The Java side of entity replication (OpenMason #135); the rules themselves are covered by ctest {@code replication}. */
class ReplicationTest {

    private static final int MOB = 0, ROCK = 1;
    private static final int CLIP = 0, HEALTH = 1;

    private static final ReplicationSchema SCHEMA = ReplicationSchema.builder()
        .type(MOB, Field.text("idle").ofFewValues().resynced(), Field.integer(100))
        .type(ROCK)
        .build();
    private static final ReplicationServer.Settings SETTINGS =
        new ReplicationServer.Settings(16, 2, 40, 10, 0.005f, 0.5f);

    private static final class Mob {
        double x, y = 64, z;
        float yaw;
        String clip = "idle";
        long health = 100;
    }

    private static final class Copy {
        double x, y, z;
        float yaw;
        String clip = "idle", data;
        long health = 100;
        int absolutes;
    }

    private static final class Copies implements ReplicationClient.Listener {
        final Map<Integer, Copy> byId = new TreeMap<>();
        final List<String> log = new ArrayList<>();
        boolean ready = true;
        int refusals;

        @Override
        public boolean ready() {
            return ready;
        }

        @Override
        public boolean spawned(int id, int type, double x, double y, double z, float yaw, String data) {
            if (refusals > 0) {
                refusals--;
                return false;
            }
            log.add("spawn " + id);
            Copy c = new Copy();
            c.data = data;
            byId.put(id, c);
            moved(id, x, y, z, yaw, false);
            return true;
        }

        @Override
        public void despawned(int id) {
            log.add("despawn " + id);
            byId.remove(id);
        }

        @Override
        public void moved(int id, double x, double y, double z, float yaw, boolean absolute) {
            Copy c = byId.get(id);
            c.x = x;
            c.y = y;
            c.z = z;
            c.yaw = yaw;
            if (absolute) c.absolutes++;
        }

        @Override
        public void integer(int id, int field, long value) {
            assertEquals(HEALTH, field);
            byId.get(id).health = value;
        }

        @Override
        public void text(int id, int field, String value) {
            assertEquals(CLIP, field);
            if (value.equals("throws")) throw new IllegalStateException("a listener that fails");
            byId.get(id).clip = value;
        }
    }

    /** A server with one viewer whose packets are handed over directly. */
    private static final class Link implements ReplicationServer.Host {
        final ReplicationServer server = new ReplicationServer(SCHEMA, SETTINGS);
        final ReplicationClient client = new ReplicationClient(SCHEMA);
        final Copies copies = new Copies();
        final Map<Integer, Mob> mobs = new TreeMap<>();
        boolean backedUp;

        Link() {
            server.viewer(1, 0, 0, 1000);
            server.resetViewer(1);
        }

        void add(int id, Mob mob) {
            mobs.put(id, mob);
            write(server.states(), id, mob);
            server.track();
            server.flush(this);
        }

        void tick() {
            ReplicationServer.States states = server.states();
            mobs.forEach((id, mob) -> write(states, id, mob));
            server.tick();
            server.flush(this);
        }

        static void write(ReplicationServer.States states, int id, Mob m) {
            states.entity(id, MOB, m.x, m.y, m.z, m.yaw).text(m.clip).integer(m.health);
        }

        @Override
        public String spawnData(int id) {
            return "größe " + id;
        }

        @Override
        public boolean send(int viewer, ReplicationPacket packet, boolean droppable) {
            if (droppable && backedUp) return false;
            assertTrue(client.receive(packet, copies));
            return true;
        }
    }

    @Test
    void copiesFollowTheirEntities() {
        Link link = new Link();
        Mob a = new Mob();
        a.clip = "läuft 🐄";
        link.add(1, a);
        link.add(2, new Mob());
        assertEquals("größe 1", link.copies.byId.get(1).data);
        assertEquals("läuft 🐄", link.copies.byId.get(1).clip);
        a.x = 3.25;
        a.health = Long.MIN_VALUE;
        a.clip = null;
        link.tick();
        Copy c = link.copies.byId.get(1);
        assertEquals(3.25, c.x);
        assertEquals(Long.MIN_VALUE, c.health);
        assertEquals("", c.clip);
        link.mobs.remove(2);
        link.server.untrack(2);
        link.server.flush(link);
        assertEquals(List.of("spawn 1", "spawn 2", "despawn 2"), link.copies.log);
    }

    /** Deltas are 1/4096 of a unit and at most 8 of them; a longer move goes as the exact pose. */
    @Test
    void movesAreRoundedToOneStepAndJumpsAreExact() {
        for (double step : new double[] {0.5, 1, -1, 3.25, -7.5, 0.00537, 7.9}) {
            Link link = new Link();
            Mob m = new Mob();
            link.add(1, m);
            m.x = step;
            link.tick();
            assertEquals(step, link.copies.byId.get(1).x, 1.0 / 4096);
            assertEquals(0, link.copies.byId.get(1).absolutes);
        }
        for (double jump : new double[] {8.5, -10, 100.125}) {
            Link link = new Link();
            Mob m = new Mob();
            link.add(1, m);
            m.z = jump;
            link.tick();
            assertEquals(jump, link.copies.byId.get(1).z);
            assertEquals(1, link.copies.byId.get(1).absolutes);
        }
    }

    /** A yaw that is never wrapped still arrives as the right heading. */
    @Test
    void yawIsSentWithinATurn() {
        for (float[] c : new float[][] {{0.7f, 0.7f}, {3605, 5}, {370, 10}, {3300, 60}, {-5, -5}, {-3605, -5}}) {
            Link link = new Link();
            Mob m = new Mob();
            link.add(1, m);
            m.yaw = c[0];
            link.tick();
            assertEquals(c[1], link.copies.byId.get(1).yaw, 0.06f);
        }
    }

    @Test
    void aLostMoveIsMadeGoodSoon() {
        Link link = new Link();
        Mob m = new Mob();
        link.add(1, m);
        m.x = 2;
        link.backedUp = true;
        link.tick();
        link.backedUp = false;
        for (int i = 0; i < 9; i++) link.tick();
        assertEquals(0, link.copies.byId.get(1).x);
        link.tick();
        assertEquals(2, link.copies.byId.get(1).x);
    }

    @Test
    void newEntitiesWaitUntilTheListenerIsReady() {
        Link link = new Link();
        link.copies.ready = false;
        Mob m = new Mob();
        link.add(1, m);
        link.add(2, new Mob());
        m.x = 5;
        m.clip = "walk";
        link.tick();
        assertTrue(link.copies.byId.isEmpty());

        link.copies.ready = true;
        link.copies.refusals = 1; // and not quite ready after all for the first one
        link.client.update(link.copies);
        assertEquals(List.of("spawn 2"), link.copies.log);
        link.client.update(link.copies);
        assertEquals(5, link.copies.byId.get(1).x);
        assertEquals("walk", link.copies.byId.get(1).clip);
    }

    @Test
    void aFailingListenerCallDoesNotLoseTheOthers() {
        Link link = new Link();
        Mob a = new Mob();
        Mob b = new Mob();
        link.add(1, a);
        link.add(2, b);
        a.clip = "throws";
        a.health = 7;
        b.health = 8;
        link.tick();
        assertEquals(7, link.copies.byId.get(1).health);
        assertEquals(8, link.copies.byId.get(2).health);
    }

    @Test
    void aDamagedPacketAsksForEverythingAgain() {
        Link link = new Link();
        link.add(1, new Mob());
        assertFalse(link.client.receive(new ReplicationPacket(new byte[] {5, 99, 1}), link.copies));
        link.client.clear();
        link.copies.byId.clear();
        link.mobs.get(1).x = 1;
        link.tick();
        assertEquals(1, link.client.unknownMoves());
        link.server.resendTo(1);
        link.server.flush(link);
        assertEquals(1, link.copies.byId.get(1).x);
    }

    @Test
    void statesMustFollowTheSchema() {
        ReplicationServer server = new ReplicationServer(SCHEMA, SETTINGS);
        assertThrows(IllegalStateException.class, () -> server.states().entity(1, MOB, 0, 0, 0, 0).integer(1));
        assertThrows(IllegalStateException.class, () -> {
            server.states().entity(1, MOB, 0, 0, 0, 0).text("x");
            server.track();
        });
        assertThrows(IllegalStateException.class, () -> server.states().entity(1, ROCK, 0, 0, 0, 0).text("x"));
        assertThrows(IllegalArgumentException.class, () -> server.states().entity(1, 9, 0, 0, 0, 0));
        assertThrows(IllegalArgumentException.class,
            () -> server.states().entity(1, MOB, 0, 0, 0, 0).text("x".repeat(5000)));
        assertThrows(IllegalArgumentException.class,
            () -> ReplicationSchema.builder().type(MOB).type(MOB));
        // Many entities: the buffer grows.
        ReplicationServer.States states = server.states();
        for (int id = 0; id < 5000; id++) states.entity(id, MOB, id, 0, 0, 0).text("clip " + id).integer(id);
        server.track();
    }

    @Test
    void worksOverTheNetFramework() throws Exception {
        PacketRegistry registry = new PacketRegistry();
        registry.register(ProtocolPhase.PLAY, PacketDirection.CLIENTBOUND, 1, ReplicationPacket.class,
            ReplicationPacket.CODEC);
        NetworkServer net = new NetworkServer(registry);
        NetworkClient peer = new NetworkClient(registry);
        try {
            net.start(null, NetAddress.tcp("127.0.0.1", 0));
            peer.connect(NetAddress.tcp("127.0.0.1", ((InetSocketAddress) net.tcpBoundAddress()).getPort()));
            long deadline = System.nanoTime() + 5_000_000_000L;
            while (net.connections().size() < 1 && System.nanoTime() < deadline) Thread.sleep(5);
            ServerConnection connection = net.connections().all().iterator().next();

            ReplicationServer server = new ReplicationServer(SCHEMA, SETTINGS);
            ReplicationClient client = new ReplicationClient(SCHEMA);
            Copies copies = new Copies();
            ReplicationServer.Host host = new ReplicationServer.Host() {
                @Override
                public String spawnData(int id) {
                    return "over the wire";
                }

                @Override
                public boolean send(int viewer, ReplicationPacket packet, boolean droppable) {
                    return connection.send(packet, droppable);
                }
            };
            server.viewer(1, 0, 0, 4);
            server.resetViewer(1);
            Mob m = new Mob();
            Link.write(server.states(), 1, m);
            server.track();
            server.flush(host);
            for (int i = 0; i < 20; i++) {
                m.x += 0.25;
                Link.write(server.states(), 1, m);
                server.tick();
                server.flush(host);
            }
            while ((copies.byId.get(1) == null || copies.byId.get(1).x < 5) && System.nanoTime() < deadline) {
                peer.inboundQueue().drain(e -> {
                    if (e.kind() == ClientInboundQueue.Kind.PACKET) {
                        assertTrue(client.receive((ReplicationPacket) e.packet(), copies));
                    }
                });
                Thread.sleep(2);
            }
            assertEquals(5, copies.byId.get(1).x);
            assertEquals("over the wire", copies.byId.get(1).data);
        } finally {
            peer.shutdown();
            net.shutdown();
        }
    }

    // ── interpolation and prediction ────────────────────────────────────────

    @Test
    void interpolatorPlaysSegmentsAndJumps() {
        long period = 50_000_000L;
        Interpolator p = new Interpolator(new Interpolator.Settings(period, 0.25f, 2, 4));
        assertFalse(p.sample(0));
        assertFalse(p.latest());
        p.seed(0, 0, 0, 350, 5, 0);
        assertFalse(p.receive(1, 2, 3, 370, Float.NaN, 0, 0, 0, 350, false, 0));
        assertTrue(p.sample(period + period / 2));
        assertEquals(0.5, p.x());
        assertEquals(1, p.y());
        assertEquals(1.5, p.z());
        assertEquals(360, p.yaw(), 1e-3f);
        assertEquals(5, p.pitch());
        assertTrue(p.receive(100, 2, 3, 0, 0, 1, 2, 3, 10, true, 2 * period));
        assertTrue(p.latest());
        assertEquals(100, p.x());
        assertThrows(IllegalArgumentException.class, () -> new Interpolator(new Interpolator.Settings(0, 0, 1, 1)));
    }

    @Test
    void predictionReplaysWhatTheServerHadNotSeen() {
        Prediction prediction = new Prediction(32, 1, 1, 1e-6);
        double[] here = {0};
        Prediction.Model model = new Prediction.Model() {
            @Override
            public void rewind(double[] state) {
                here[0] = state[0];
            }

            @Override
            public void replay(double[] command, double[] predicted, double[] state) {
                state[0] += command[0];
                here[0] = state[0];
            }
        };
        for (int i = 1; i <= 5; i++) {
            here[0] += i;
            assertEquals(i, prediction.predicted(new double[] {i}, here));
        }
        assertEquals(Prediction.Answer.MATCH, prediction.answered(2, new double[] {3}, model));
        assertEquals(15, here[0]);
        assertEquals(Prediction.Answer.REWOUND, prediction.answered(3, new double[] {3}, model)); // a wall
        assertEquals(12, here[0]);
        assertEquals(Prediction.Answer.OLD, prediction.answered(3, new double[] {0}, model));
        assertEquals(Prediction.Answer.MATCH, prediction.answered(4, new double[] {7}, model));
        prediction.reset();
        assertEquals(Prediction.Answer.OLD, prediction.answered(5, new double[] {99}, model));
        assertNull(MasonReplication.unavailableReason());
    }
}
