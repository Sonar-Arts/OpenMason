// Entity replication as a C++ game uses it (mason/host/replication.hpp): states, packets, copies, and a listener that refuses or
// fails. The rules are replication_test's. Plain CHECKs.

#include "mason/host/packets.hpp"
#include "mason/host/replication.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using namespace mason::host;
using Field = ReplicationSchema::Field;

template <class Call>
std::string refused(const Call& call) {
    try {
        call();
    } catch (const Error& e) {
        return e.what();
    }
    return "";
}

constexpr int32_t MOB = 0, ROCK = 1;
constexpr int32_t CLIP = 0, HEALTH = 1;

ReplicationSchema schema() {
    ReplicationSchema s;
    s.type(MOB, {Field::text("idle").of_few_values().resynced(), Field::integer(100)}).type(ROCK);
    return s;
}

constexpr ReplicationSettings settings{.cell_size = 16, .exit_margin = 2, .resync_ticks = 40, .dropped_ticks = 10, .min_move = 0.005f, .min_yaw = 0.5f};

struct Mob {
    double x = 0, y = 64, z = 0;
    float yaw = 0;
    std::string clip = "idle";
    int64_t health = 100;
};

struct Copy {
    double x = 0, y = 0, z = 0;
    float yaw = 0;
    std::string clip = "idle", data;
    int64_t health = 100;
    int absolutes = 0;
};

struct Copies : ReplicationListener {
    std::map<int32_t, Copy> by_id;
    std::vector<std::string> log;
    bool is_ready = true;
    int refusals = 0;

    bool ready() override { return is_ready; }
    bool spawned(int32_t id, int32_t type, double x, double y, double z, float yaw, const std::string& data) override {
        CHECK(type == MOB);
        if (refusals > 0) {
            refusals--;
            return false;
        }
        log.push_back("spawn " + std::to_string(id));
        by_id[id].data = data;
        moved(id, x, y, z, yaw, false);
        if (data == "throws") throw std::runtime_error("a copy that fails");
        return true;
    }
    void despawned(int32_t id) override {
        log.push_back("despawn " + std::to_string(id));
        by_id.erase(id);
    }
    void moved(int32_t id, double x, double y, double z, float yaw, bool absolute) override {
        Copy& c = by_id.at(id);
        c.x = x;
        c.y = y;
        c.z = z;
        c.yaw = yaw;
        if (absolute) c.absolutes++;
    }
    void integer(int32_t id, int32_t field, int64_t value) override {
        CHECK(field == HEALTH);
        by_id.at(id).health = value;
    }
    void text(int32_t id, int32_t field, const std::string& value) override {
        CHECK(field == CLIP);
        if (value == "throws") throw std::runtime_error("a listener that fails");
        by_id.at(id).clip = value;
    }
};

// A server with one viewer, whose packets go through their codec and are handed over directly.
struct Link : ReplicationHost {
    std::vector<std::string> warnings;
    ReplicationServer server{schema(), settings};
    ReplicationClient client{schema(), [this](const std::string& w) { warnings.push_back(w); }};
    Copies copies;
    std::map<int32_t, Mob> mobs;
    std::string data = "gr\xC3\xB6\xC3\x9F" "e ";
    bool backed_up = false;
    int lost = 0, droppables = 0;
    size_t bytes = 0;

    Link() {
        server.viewer(1, 0, 0, 1000);
        server.reset_viewer(1);
    }
    void add(int32_t id, const Mob& mob) {
        mobs[id] = mob;
        write(server.states(), id, mob);
        server.track();
        server.flush(*this);
    }
    void tick() {
        ReplicationServer::States& states = server.states();
        for (const auto& [id, mob] : mobs) write(states, id, mob);
        server.tick();
        server.flush(*this);
    }
    static void write(ReplicationServer::States& states, int32_t id, const Mob& m) {
        states.entity(id, MOB, m.x, m.y, m.z, m.yaw).text(m.clip).integer(m.health);
    }
    std::string spawn_data(int32_t id) override { return data == "throws" ? data : data + std::to_string(id); }
    bool send(int32_t viewer, ReplicationPacket packet, bool droppable) override {
        CHECK(viewer == 1);
        bytes += packet.data.size();
        droppables += droppable ? 1 : 0;
        if (droppable && backed_up) {
            lost++;
            return false;
        }
        PacketBuffer wire;
        ReplicationPacket::encode(wire, packet);
        const ReplicationPacket there = ReplicationPacket::decode(wire);
        CHECK(there.data == packet.data && wire.remaining() == 0 && client.receive(there, copies));
        return true;
    }
};

void test_copies_follow() {
    Link link;
    Mob a;
    a.clip = "l\xC3\xA4uft";
    link.add(1, a);
    link.add(2, {});
    CHECK(link.copies.by_id[1].data == "gr\xC3\xB6\xC3\x9F" "e 1" && link.copies.by_id[1].clip == a.clip && link.copies.by_id[1].y == 64);
    link.mobs[1].x = 3.25;
    link.mobs[1].health = std::numeric_limits<int64_t>::min();
    link.mobs[1].clip.clear();
    link.tick();
    const Copy& c = link.copies.by_id[1];
    CHECK(c.x == 3.25 && c.health == std::numeric_limits<int64_t>::min() && c.clip.empty());
    CHECK(link.droppables == 1);
    link.mobs.erase(2);
    link.server.untrack(2);
    link.server.flush(link);
    CHECK((link.copies.log == std::vector<std::string>{"spawn 1", "spawn 2", "despawn 2"}));
    link.server.viewer(1, 10'000, 0, 4);  // it went away
    link.tick();
    CHECK(link.copies.by_id.empty());
}

// A text of few values goes over once.
void test_few_values() {
    Link link;
    Mob m;
    m.clip = std::string(60, 'c');
    link.add(1, m);
    const size_t first = link.bytes;
    link.add(2, m);
    CHECK(link.bytes - first < first - 50 && link.copies.by_id[2].clip == m.clip);
}

// Deltas are 1/4096 of a unit and at most 8 of them; a longer move goes as the exact pose.
void test_moves() {
    for (const double step : {0.5, 1.0, -1.0, 3.25, -7.5, 0.00537, 7.9, 8.5, -10.0, 100.125}) {
        Link link;
        link.add(1, {});
        link.mobs[1].x = step;
        link.mobs[1].yaw = 3605;
        link.tick();
        const Copy& c = link.copies.by_id[1];
        const bool jump = std::fabs(step) > 8;
        CHECK(jump ? c.x == step : std::fabs(c.x - step) <= 1.0 / 4096);
        CHECK(c.absolutes == (jump ? 1 : 0) && (jump ? c.yaw == 3605 : std::fabs(c.yaw - 5) < 0.06f));
    }
}

void test_lost_moves() {
    Link link;
    link.add(1, {});
    link.mobs[1].x = 2;
    link.backed_up = true;
    link.tick();
    link.backed_up = false;
    for (int i = 0; i < 9; i++) link.tick();
    CHECK(link.lost == 1 && link.copies.by_id[1].x == 0);
    link.tick();
    CHECK(link.copies.by_id[1].x == 2);
}

void test_spawns_wait() {
    Link link;
    link.copies.is_ready = false;
    link.add(1, {});
    link.add(2, {});
    link.mobs[1].x = 5;
    link.mobs[1].clip = "walk";
    link.tick();
    CHECK(link.copies.by_id.empty());
    link.copies.is_ready = true;
    link.copies.refusals = 1;  // and not quite ready after all for the first one
    link.client.update(link.copies);
    CHECK((link.copies.log == std::vector<std::string>{"spawn 2"}));
    link.mobs[1].health = 3;  // it is offered again as it is then
    link.tick();
    CHECK(link.copies.by_id[1].x == 5 && link.copies.by_id[1].clip == "walk" && link.copies.by_id[1].health == 3);
    CHECK((link.copies.log == std::vector<std::string>{"spawn 2", "spawn 1"}) && link.warnings.empty());
}

void test_failing_listener() {
    Link link;
    link.add(1, {});
    link.add(2, {});
    link.mobs[1].clip = "throws";
    link.mobs[1].health = 7;
    link.mobs[2].health = 8;
    link.tick();
    CHECK(link.copies.by_id[1].health == 7 && link.copies.by_id[2].health == 8 && link.warnings.size() == 1);
    CHECK(link.warnings[0] == "Applying an update to the copy of entity 1 failed: a listener that fails");
    // A spawn that fails is not offered again, and its fields follow.
    link.data = "throws";
    Mob m;
    m.health = 9;
    link.add(3, m);
    link.client.update(link.copies);
    CHECK(link.copies.log.size() == 3 && link.copies.by_id[3].health == 9 && link.warnings.size() == 2);
}

void test_damage_and_resends() {
    Link link;
    link.add(1, {});
    CHECK(!link.client.receive({{5, 99, 1}}, link.copies));
    link.client.clear();
    link.copies.by_id.clear();
    link.mobs[1].x = 1;
    link.tick();
    CHECK(link.client.unknown_moves() == 1);
    link.server.resend_to(1);
    link.server.flush(link);
    CHECK(link.copies.by_id[1].x == 1);
    link.copies.by_id[1].health = 1;  // what the client guessed
    link.server.resend_field(1, 1, HEALTH);
    link.server.flush(link);
    CHECK(link.copies.by_id[1].health == 100);
    link.server.remove_viewer(1);
    link.mobs[1].x = 2;
    link.tick();
    CHECK(link.copies.by_id[1].x == 1);
}

void test_states_follow_the_schema() {
    ReplicationServer server(schema(), settings);
    const auto mob = [&]() -> ReplicationServer::States& { return server.states().entity(1, MOB, 0, 0, 0, 0); };
    CHECK(refused([&] { mob().integer(1); }) == "field 0 of the schema is not an integer");
    CHECK(refused([&] { mob().text("x").text("y"); }) == "field 1 of the schema is not a text");
    CHECK(refused([&] { mob().text("x"), server.track(); }) == "field 1 of the last entity is missing");
    CHECK(refused([&] { mob().text("x").entity(2, ROCK, 0, 0, 0, 0); }) == "field 1 of the last entity is missing");
    CHECK(!refused([&] { mob().text("x").integer(1).integer(2); }).empty());
    CHECK(!refused([&] { server.states().entity(1, ROCK, 0, 0, 0, 0).text("x"); }).empty());
    CHECK(refused([&] { server.states().entity(1, 9, 0, 0, 0, 0); }) == "entity type 9 is not registered");
    CHECK(!refused([&] { mob().text(std::string(5000, 'x')); }).empty());
    CHECK(!refused([] { ReplicationSchema().type(MOB).type(MOB); }).empty());
    CHECK(!refused([] { ReplicationServer never(ReplicationSchema().type(MOB, std::vector<Field>(9, Field::integer(0))), settings); }).empty());
    ReplicationServer::States& states = server.states();
    for (int32_t id = 0; id < 5000; id++) states.entity(id, MOB, id, 0, 0, 0).text("clip " + std::to_string(id)).integer(id);
    server.track();
    server.tick();  // the states were used up
    PacketBuffer large;
    CHECK(!refused([&] { ReplicationPacket::encode(large, {std::vector<uint8_t>(65537)}); }).empty());
}

// The game registers the packet like its own.
void test_in_a_protocol() {
    PacketRegistry packets;
    packets.add<ReplicationPacket>(PacketDirection::clientbound, 1, "Replication", ReplicationPacket::encode, ReplicationPacket::decode);
    PacketBuffer wire;
    packets.encode(PacketDirection::clientbound, Packet::of(ReplicationPacket{{1, 2, 3}}), wire);
    const Packet there = packets.decode(PacketDirection::clientbound, wire);
    CHECK(there.as<ReplicationPacket>() != nullptr && (there.as<ReplicationPacket>()->data == std::vector<uint8_t>{1, 2, 3}));
}

}  // namespace

int main() {
    test_copies_follow();
    test_few_values();
    test_moves();
    test_lost_moves();
    test_spawns_wait();
    test_failing_listener();
    test_damage_and_resends();
    test_states_follow_the_schema();
    test_in_a_protocol();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("host_replication ok");
    return 0;
}
