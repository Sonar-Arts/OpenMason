// Mason entity replication (mrp_*, OpenMason #135): a small world of walking entities, its server and
// its clients in one process. Interest, spawns, deltas, lost deltas, fields, held-back spawns,
// resends, hostile bytes; the interpolation against the rules written out plainly; prediction.

#include "mason/replication.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <random>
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

using Bytes = std::vector<uint8_t>;

template <class T>
void put(Bytes& out, T value) {
    uint8_t raw[sizeof(T)];
    std::memcpy(raw, &value, sizeof(T));
    out.insert(out.end(), raw, raw + sizeof(T));
}

template <class T>
T get(const uint8_t*& at) {
    T value;
    std::memcpy(&value, at, sizeof(T));
    at += sizeof(T);
    return value;
}

constexpr int32_t kMob = 3;   // clip (common text, resync), name (text), health (int, default 100)
constexpr int32_t kRock = 7;  // no fields

mrp_schema* make_schema() {
    mrp_schema* s = mrp_schema_create();
    const mrp_field mob[] = {{MRP_TEXT, MRP_FIELD_COMMON | MRP_FIELD_RESYNC, 0, "idle"},
                             {MRP_TEXT, 0, 0, nullptr},
                             {MRP_INT, 0, 100, nullptr}};
    CHECK(mrp_schema_type(s, kMob, mob, 3) == MRP_OK);
    CHECK(mrp_schema_type(s, kRock, nullptr, 0) == MRP_OK);
    CHECK(mrp_schema_type(s, kRock, nullptr, 0) == MRP_ERR_ARG);
    CHECK(mrp_schema_type(s, -1, nullptr, 0) == MRP_ERR_ARG);
    CHECK(mrp_schema_type(s, 9, mob, MRP_MAX_FIELDS + 1) == MRP_ERR_ARG);
    return s;
}

constexpr mrp_config kConfig{16.0, 2, 40, 10, 0.005f, 0.5f, 0};

struct Mob {
    int32_t type = kMob;
    double x = 0, y = 64, z = 0;
    float yaw = 0;
    std::string clip = "idle", name;
    int64_t health = 100;
    std::string data;
};

struct Copy {
    int32_t type = 0;
    double x = 0, y = 0, z = 0;
    float yaw = 0;
    std::string clip = "idle", name;
    int64_t health = 100;
    std::string data;
    int moves = 0, absolutes = 0;
};

struct Client {
    mrp_client* mirror;
    std::map<int32_t, Copy> copies;
    int spawns = 0, despawns = 0, fields = 0;
    bool ready = true;
    int32_t capacity = MRP_MAX_RECORD;

    explicit Client(const mrp_schema* s) : mirror(mrp_client_create(s)) {}
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() { mrp_client_destroy(mirror); }

    void read_field(const uint8_t*& at, Copy& c) {
        const auto field = get<int32_t>(at);
        const auto kind = get<int32_t>(at);
        if (kind == MRP_INT) {
            CHECK(field == 2);
            c.health = get<int64_t>(at);
            return;
        }
        const auto length = get<int32_t>(at);
        (field == 0 ? c.clip : c.name).assign(reinterpret_cast<const char*>(at), static_cast<size_t>(length));
        at += length;
    }

    void drain() {
        Bytes buffer(static_cast<size_t>(capacity));
        int32_t n = 0;
        while ((n = mrp_client_events(mirror, ready ? 1 : 0, buffer.data(), capacity)) > 0) {
            const uint8_t* at = buffer.data();
            while (at < buffer.data() + n) event(at);
            CHECK(at == buffer.data() + n);
        }
        CHECK(n == 0);
    }

    void event(const uint8_t*& at) {
        const auto kind = get<int32_t>(at);
        const auto id = get<int32_t>(at);
        if (kind == MRP_EVENT_SPAWN) {
            spawns++;
            CHECK(!copies.contains(id));
            Copy& c = copies[id];
            c = Copy{};
            c.type = get<int32_t>(at);
            pose(at, c);
            const auto length = get<int32_t>(at);
            c.data.assign(reinterpret_cast<const char*>(at), static_cast<size_t>(length));
            at += length;
            for (auto count = get<int32_t>(at); count > 0; count--) read_field(at, c);
            return;
        }
        CHECK(copies.contains(id));
        if (kind == MRP_EVENT_DESPAWN) {
            despawns++;
            copies.erase(id);
        } else if (kind == MRP_EVENT_FIELD) {
            fields++;
            read_field(at, copies[id]);
        } else {
            CHECK(kind == MRP_EVENT_MOVE || kind == MRP_EVENT_ABSOLUTE);
            pose(at, copies[id]);
            (kind == MRP_EVENT_MOVE ? copies[id].moves : copies[id].absolutes)++;
        }
    }

    static void pose(const uint8_t*& at, Copy& c) {
        c.x = get<double>(at);
        c.y = get<double>(at);
        c.z = get<double>(at);
        c.yaw = get<float>(at);
    }
};

struct World {
    mrp_schema* schema = make_schema();
    mrp_server* server = mrp_server_create(schema, &kConfig);
    std::map<int32_t, Mob> mobs;
    std::map<int32_t, Client*> clients;
    int32_t packet = MRP_MAX_RECORD;
    bool lose_moves = false;
    size_t reliable_bytes = 0, droppable_bytes = 0;
    std::vector<Bytes> recorded;

    World() = default;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    ~World() {
        mrp_server_destroy(server);
        mrp_schema_destroy(schema);
    }

    static void write(Bytes& out, int32_t id, const Mob& m) {
        put(out, id);
        put(out, m.type);
        put(out, m.x);
        put(out, m.y);
        put(out, m.z);
        put(out, m.yaw);
        if (m.type != kMob) return;
        for (const std::string* text : {&m.clip, &m.name}) {
            put(out, static_cast<int32_t>(text->size()));
            out.insert(out.end(), text->begin(), text->end());
        }
        put(out, m.health);
    }

    void add(int32_t id, const Mob& m) {
        mobs[id] = m;
        Bytes state;
        write(state, id, m);
        CHECK(mrp_server_track(server, state.data(), static_cast<int32_t>(state.size())) == MRP_OK);
        flush();
    }

    void remove(int32_t id) {
        mobs.erase(id);
        CHECK(mrp_server_untrack(server, id) == MRP_OK);
        flush();
    }

    void look(int32_t viewer, double x, double z, int32_t range) {
        CHECK(mrp_server_viewer(server, viewer, x, z, range) == MRP_OK);
    }

    void join(int32_t viewer, Client& c, double x, double z, int32_t range) {
        clients[viewer] = &c;
        look(viewer, x, z, range);
        CHECK(mrp_server_viewer_reset(server, viewer) == MRP_OK);
        flush();
    }

    void tick() {
        Bytes states;
        for (const auto& [id, m] : mobs) write(states, id, m);
        CHECK(mrp_server_tick(server, states.data(), static_cast<int32_t>(states.size())) == MRP_OK);
        flush();
    }

    void flush() {
        int32_t ids[2];
        int32_t n = 0;
        while ((n = mrp_server_wanted(server, ids, 2)) > 0) {
            for (int32_t i = 0; i < n; i++) {
                const std::string& data = mobs.at(ids[i]).data;
                CHECK(mrp_server_spawn_data(server, ids[i], data.data(), static_cast<int32_t>(data.size())) == MRP_OK);
            }
        }
        const int32_t waiting = mrp_server_emit(server);
        std::vector<int32_t> viewers(static_cast<size_t>(waiting));
        CHECK(mrp_server_outgoing(server, viewers.data(), waiting) == waiting);
        Bytes out(static_cast<size_t>(packet));
        for (const int32_t viewer : viewers) {
            for (const int32_t droppable : {0, 1}) {
                bool lost = false;
                while ((n = mrp_server_take(server, viewer, droppable, out.data(), packet)) > 0) {
                    (droppable != 0 ? droppable_bytes : reliable_bytes) += static_cast<size_t>(n);
                    if (droppable != 0 && lose_moves) {
                        lost = true;
                        continue;
                    }
                    Client* c = clients.at(viewer);
                    recorded.emplace_back(out.begin(), out.begin() + n);
                    CHECK(mrp_client_ingest(c->mirror, out.data(), n) == MRP_OK);
                    c->drain();
                }
                CHECK(n == 0);
                if (lost) CHECK(mrp_server_dropped(server, viewer) == MRP_OK);
            }
        }
    }
};

float turned(float a, float b) { return std::fabs(std::remainder(a - b, 360.0f)); }

void check_same(const Copy& c, const Mob& m, double slack) {
    CHECK(c.type == m.type);
    CHECK(std::fabs(c.x - m.x) <= slack && std::fabs(c.y - m.y) <= slack && std::fabs(c.z - m.z) <= slack);
    CHECK(turned(c.yaw, m.yaw) <= 0.6f);
    CHECK(c.clip == m.clip && c.name == m.name && c.health == m.health);
}

void test_arguments() {
    CHECK(mrp_abi_version() == MRP_ABI_VERSION);
    mrp_schema* s = make_schema();
    CHECK(mrp_server_create(nullptr, &kConfig) == nullptr);
    mrp_config bad = kConfig;
    bad.cell_size = 0;
    CHECK(mrp_server_create(s, &bad) == nullptr);
    CHECK(std::strlen(mrp_last_error()) > 0);
    mrp_server* server = mrp_server_create(s, &kConfig);
    CHECK(mrp_server_tick(server, "abc", 3) == MRP_ERR_ARG);
    CHECK(mrp_server_viewer_reset(server, 1) == MRP_ERR_ARG);
    CHECK(mrp_server_untrack(server, 1) == MRP_OK);
    Bytes state;
    Mob stranger;
    stranger.type = 99;
    World::write(state, 1, stranger);
    CHECK(mrp_server_track(server, state.data(), static_cast<int32_t>(state.size())) == MRP_ERR_ARG);
    CHECK(mrp_client_create(nullptr) == nullptr);
    mrp_server_destroy(server);
    mrp_schema_destroy(s);
}

void test_spawns_carry_the_state() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    Mob plain;
    plain.data = "brown";
    w.add(1, plain);
    CHECK(c.spawns == 1 && c.copies[1].data == "brown");
    Mob hurt;
    hurt.clip = "walk";
    hurt.name = "Bess";
    hurt.health = -5;
    hurt.x = -30.25;
    w.add(2, hurt);
    check_same(c.copies[2], hurt, 0);
    Mob rock;
    rock.type = kRock;
    rock.y = -1e9 + 0.5;
    w.add(3, rock);
    CHECK(c.copies[3].y == rock.y);

    // A late viewer is told the same, current now.
    w.mobs[1].health = 40;
    w.tick();
    Client late(w.schema);
    w.join(2, late, 0, 0, 4);
    CHECK(late.spawns == 3);
    check_same(late.copies[1], w.mobs[1], 0);
    check_same(late.copies[2], hurt, 0);
}

void test_interest() {
    World w;
    Client c(w.schema);
    w.join(1, c, 8, 8, 4);
    Mob m;
    m.x = 7 * 16 + 8;  // 7 cells away
    w.add(1, m);
    w.tick();
    CHECK(c.spawns == 0);
    const auto walk = [&w](double to, int ticks) {
        const double from = w.mobs[1].x;
        for (int i = 1; i <= ticks; i++) {
            w.mobs[1].x = from + (to - from) * i / ticks;
            w.tick();
        }
        w.tick();  // a crossing is judged on the next tick
    };
    walk(4 * 16 + 8, 60);
    CHECK(c.spawns == 1);
    check_same(c.copies[1], w.mobs[1], 0.01);
    walk(6 * 16 + 8, 60);  // within the margin
    CHECK(c.despawns == 0);
    walk(7 * 16 + 8, 60);
    CHECK(c.despawns == 1 && c.copies.empty());

    // The viewer moving, and its range changing, judge everything again.
    w.look(1, 3 * 16 + 8, 8, 4);
    w.tick();
    CHECK(c.spawns == 2);
    w.look(1, 3 * 16 + 8, 8, 1);
    w.tick();
    CHECK(c.despawns == 2);
    w.look(1, 3 * 16 + 8, 8, -1);  // told nothing
    w.mobs[1].x = 3 * 16;
    w.tick();
    w.tick();
    CHECK(c.spawns == 2);
    w.look(1, 3 * 16 + 8, 8, 0);
    w.tick();
    CHECK(c.spawns == 3);
    w.remove(1);
    CHECK(c.despawns == 3 && c.copies.empty());

    // Cells are floors: -0.5 is in cell -1.
    m.x = -0.5;
    w.look(1, 0.5, 8, 0);
    w.add(2, m);
    CHECK(c.spawns == 3);
    w.look(1, -8, 8, 0);
    w.tick();
    CHECK(c.spawns == 4);
}

// The mirror's base is the server's, exactly, however long they walk.
void test_deltas_do_not_drift() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 1000);
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> step(-0.3, 0.3);
    for (int32_t id = 1; id <= 20; id++) {
        Mob m;
        m.x = id * 1e7 * (id % 2 == 0 ? 1 : -1) * (id > 10 ? 1 : 0) + id;
        w.add(id, m);
        if (id > 10) w.look(1, m.x, 0, 100000000);
    }
    w.look(1, 0, 0, 100000000);
    for (int t = 0; t < 400; t++) {
        for (auto& [id, m] : w.mobs) {
            m.x += step(rng);
            m.z += step(rng);
            m.yaw += static_cast<float>(step(rng) * 90) + 20.0f;  // never wrapped
            if (rng() % 97 == 0) m.y += 30;                        // a jump
            if (rng() % 31 == 0) m.clip = "clip" + std::to_string(rng() % 6);
            if (rng() % 50 == 0) m.health = static_cast<int64_t>(rng()) - 2000000000;
        }
        w.tick();
        for (const auto& [id, m] : w.mobs) check_same(c.copies[id], m, 0.0051);
    }
    CHECK(c.copies[1].moves > 300 && c.copies[1].absolutes >= 9);
}

void test_quiet_when_nothing_changes() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    w.reliable_bytes = 0;
    for (int t = 0; t < 39; t++) {
        w.mobs[1].x += 0.0001;  // below the threshold until it adds up
        w.mobs[1].yaw = t % 2 == 0 ? 0.4f : 360.0f;
        w.tick();
    }
    CHECK(w.reliable_bytes == 0 && w.droppable_bytes == 0);
    w.tick();  // the 40th: absolute, with the resync field
    CHECK(c.copies[1].absolutes == 1 && c.fields == 1);
    w.mobs[1].x = std::numeric_limits<double>::quiet_NaN();
    for (int t = 0; t < 50; t++) w.tick();
    CHECK(c.copies[1].absolutes == 1 && std::isfinite(c.copies[1].x));
}

void test_lost_moves() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    w.mobs[1].x += 1;
    w.lose_moves = true;
    w.tick();
    w.lose_moves = false;
    CHECK(c.copies[1].x == 0);
    int ticks = 0;
    while (c.copies[1].absolutes == 0 && ticks < 40) {
        w.tick();
        ticks++;
    }
    CHECK(ticks == 10);
    CHECK(c.copies[1].x == 1);
}

void test_common_texts() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    const auto cost = [&w](const std::string& clip) {
        w.reliable_bytes = 0;
        w.mobs[1].clip = clip;
        w.tick();
        CHECK(w.clients[1]->copies[1].clip == clip);
        return w.reliable_bytes;
    };
    CHECK(cost("walking") == 3 + 1 + 1 + 7);
    CHECK(cost("grazing") == 3 + 1 + 1 + 7);
    CHECK(cost("walking") == 3 + 1);
    for (int i = 0; i < 400; i++) cost("generated " + std::to_string(i));  // more than the table holds
    CHECK(cost("generated 0") == 3 + 1);
    CHECK(cost(std::string(1000, 'x')) > 1000);
    CHECK(cost(std::string(1000, 'x') + "y") > 1000);
    CHECK(cost("walking") == 3 + 1);
    cost("");
}

void test_held_back_spawns() {
    World w;
    Client c(w.schema);
    c.ready = false;
    w.join(1, c, 0, 0, 4);
    for (int32_t id = 1; id <= 3; id++) w.add(id, Mob{});
    CHECK(c.spawns == 0);
    for (int t = 0; t < 25; t++) {
        w.mobs[1].x += 0.5;
        w.mobs[2].name = "n" + std::to_string(t);
        w.tick();
    }
    w.remove(3);
    CHECK(c.spawns == 0 && c.despawns == 0);
    c.ready = true;
    c.drain();
    CHECK(c.spawns == 2 && c.copies.size() == 2 && c.despawns == 0);
    check_same(c.copies[1], w.mobs[1], 0.001);
    check_same(c.copies[2], w.mobs[2], 0);

    // The host could not make one after all: it comes again, as it is by then.
    c.copies.erase(2);
    CHECK(mrp_client_defer(c.mirror, 2) == MRP_OK);
    c.ready = false;
    w.mobs[2].name = "later";
    w.mobs[1].x += 1;
    w.tick();
    CHECK(!c.copies.contains(2));
    check_same(c.copies[1], w.mobs[1], 0.001);  // the others go on
    c.ready = true;
    c.drain();
    check_same(c.copies[2], w.mobs[2], 0);
}

void test_ids_used_again() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    // Gone and back while the host is not listening: one despawn, then the new one.
    c.ready = false;
    w.remove(1);
    Mob next;
    next.type = kRock;
    w.add(1, next);
    CHECK(c.despawns == 1 && c.copies.empty());
    c.ready = true;
    c.drain();
    CHECK(c.spawns == 2 && c.copies[1].type == kRock);
}

void test_small_packets() {
    World w;
    w.packet = 80;
    Client c(w.schema);
    c.capacity = 160;
    for (int32_t id = 1; id <= 300; id++) {
        Mob m;
        m.name = "mob " + std::to_string(id);
        m.data = "data";
        w.add(id, m);
    }
    w.join(1, c, 0, 0, 4);
    CHECK(c.spawns == 300);
    for (auto& [id, m] : w.mobs) m.x += 0.25 * (id % 8);
    w.tick();
    for (const auto& [id, m] : w.mobs) check_same(c.copies[id], m, 0.001);
    for (const Bytes& p : w.recorded) CHECK(p.size() <= 80);

    // A record that does not fit is refused, not cut, and still there for a larger buffer.
    w.mobs[1].name = std::string(500, 'n');
    Bytes states;
    World::write(states, 1, w.mobs[1]);
    CHECK(mrp_server_tick(w.server, states.data(), static_cast<int32_t>(states.size())) == MRP_OK);
    CHECK(mrp_server_emit(w.server) == 1);
    Bytes out(MRP_MAX_RECORD);
    CHECK(mrp_server_take(w.server, 1, 0, out.data(), 80) == MRP_ERR_SPACE);
    const int32_t n = mrp_server_take(w.server, 1, 0, out.data(), MRP_MAX_RECORD);
    CHECK(n > 500);
    CHECK(mrp_client_ingest(c.mirror, out.data(), n) == MRP_OK);
    CHECK(mrp_client_events(c.mirror, 1, out.data(), 160) == MRP_ERR_SPACE);
    CHECK(mrp_client_events(c.mirror, 1, out.data(), MRP_MAX_RECORD) > 500);
}

void test_resend_heals_anything() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    for (int32_t id = 1; id <= 5; id++) {
        Mob m;
        m.clip = "clip" + std::to_string(id);
        w.add(id, m);
    }
    // The client misses everything of a few ticks: a spawn, a despawn, new common texts, moves.
    Client elsewhere(w.schema);
    w.clients[1] = &elsewhere;
    CHECK(mrp_client_ingest(elsewhere.mirror, w.recorded[0].data(), static_cast<int32_t>(w.recorded[0].size())) == MRP_OK);
    {
        const Bytes keep;
        w.mobs.erase(2);
        CHECK(mrp_server_untrack(w.server, 2) == MRP_OK);
        Mob six;
        six.clip = "unheard of";
        w.mobs[6] = six;
        Bytes states;
        World::write(states, 6, six);
        CHECK(mrp_server_track(w.server, states.data(), static_cast<int32_t>(states.size())) == MRP_OK);
        w.mobs[1].x += 2;
        w.mobs[3].clip = "clip9";
        states.clear();
        for (const auto& [id, m] : w.mobs) World::write(states, id, m);
        CHECK(mrp_server_tick(w.server, states.data(), static_cast<int32_t>(states.size())) == MRP_OK);
        CHECK(mrp_server_emit(w.server) == 1);
        Bytes lost(MRP_MAX_RECORD);
        while (mrp_server_take(w.server, 1, 0, lost.data(), MRP_MAX_RECORD) > 0) {}
        while (mrp_server_take(w.server, 1, 1, lost.data(), MRP_MAX_RECORD) > 0) {}
    }
    w.clients[1] = &c;
    CHECK(mrp_server_viewer_resend(w.server, 1) == MRP_OK);
    w.flush();
    CHECK(c.copies.size() == 5 && !c.copies.contains(2));
    w.mobs[1].x += 0.5;
    w.mobs[4].clip = "unheard of";
    w.tick();
    for (const auto& [id, m] : w.mobs) check_same(c.copies[id], m, 0.001);
    CHECK(c.spawns == 6);  // the copies that were right stayed
}

void test_resend_fields() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    c.copies[1].name = "guessed";
    CHECK(mrp_server_resend_fields(w.server, 1, 1, 1u << 1) == MRP_OK);
    CHECK(mrp_server_resend_fields(w.server, 1, 77, 1) == MRP_OK);
    CHECK(mrp_server_resend_fields(w.server, 5, 1, 1) == MRP_OK);
    w.flush();
    CHECK(c.fields == 1 && c.copies[1].name.empty());
}

void test_two_viewers_and_a_rejoin() {
    World w;
    Client a(w.schema);
    Client b(w.schema);
    w.join(1, a, 0, 0, 2);
    w.join(2, b, 320, 0, 2);
    w.add(1, Mob{});
    CHECK(a.spawns == 1 && b.spawns == 0);
    Client again(w.schema);
    w.join(1, again, 0, 0, 2);  // same player, an empty client
    CHECK(again.spawns == 1);
    w.mobs[1].x += 1;
    w.tick();
    CHECK(again.copies[1].x == 1 && a.copies[1].x == 0);
    CHECK(mrp_server_viewer_remove(w.server, 1) == MRP_OK);
    w.mobs[1].x += 1;
    w.tick();
    CHECK(again.copies[1].x == 1);
    CHECK(mrp_server_clear(w.server) == MRP_OK);
    CHECK(mrp_server_emit(w.server) == 0);
}

// Whatever arrives, the mirror neither crashes nor lists something the host cannot read.
void test_hostile_bytes() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 40);
    std::mt19937 rng(9);
    for (int32_t id = 1; id <= 12; id++) w.add(id, Mob{});
    for (int t = 0; t < 60; t++) {
        for (auto& [id, m] : w.mobs) {
            m.x += 0.2;
            if (rng() % 9 == 0) m.clip = "c" + std::to_string(rng() % 20);
            if (rng() % 9 == 0) m.name = std::string(rng() % 40, 'q');
        }
        w.tick();
    }
    const auto feed = [&](const Bytes& bytes, Client& to) {
        const Bytes exact(bytes);  // its own allocation: a read past the end is seen by ASan
        const int32_t r = mrp_client_ingest(to.mirror, exact.data(), static_cast<int32_t>(exact.size()));
        CHECK(r == MRP_OK || r == MRP_ERR_DATA);
        to.drain();
    };
    for (int round = 0; round < 40; round++) {
        Client victim(w.schema);
        for (Bytes p : w.recorded) {
            const uint32_t what = rng() % 4;
            if (what == 1) p.resize(rng() % (p.size() + 1));
            for (uint32_t i = 0; what == 2 && i < 1 + rng() % 4; i++) p[rng() % p.size()] = static_cast<uint8_t>(rng());
            feed(p, victim);
        }
    }
    Client noise(w.schema);
    for (int round = 0; round < 20000; round++) {
        Bytes p(1 + rng() % 60);
        for (uint8_t& b : p) b = static_cast<uint8_t>(rng() % 5 == 0 ? rng() : rng() % 8);
        feed(p, noise);
    }
    CHECK(mrp_client_ingest(noise.mirror, nullptr, 0) == MRP_OK);
    CHECK(mrp_client_ingest(noise.mirror, nullptr, 4) == MRP_ERR_ARG);
}

void test_unknown_moves() {
    World w;
    Client c(w.schema);
    w.join(1, c, 0, 0, 4);
    w.add(1, Mob{});
    CHECK(mrp_client_clear(c.mirror) == MRP_OK);
    for (int t = 0; t < 7; t++) {
        w.mobs[1].x += 1;
        w.tick();
    }
    CHECK(mrp_client_unknown_moves(c.mirror) == 7);
}

// ── interpolation ───────────────────────────────────────────────────────────

constexpr int64_t kPeriod = 50000000;
constexpr mrp_interp_config kInterp{kPeriod, 0.25f, 2, 4.0};

struct Playback {
    std::vector<uint64_t> state = std::vector<uint64_t>(static_cast<size_t>(mrp_interp_size() + 7) / 8);
    double shown[5] = {};

    Playback() { CHECK(mrp_interp_init(state.data(), &kInterp) == MRP_OK); }

    void seed(double x, float yaw, int64_t now) {
        CHECK(mrp_interp_seed(state.data(), x, 0, 0, yaw, 0, now) == MRP_OK);
        shown[0] = x;
        shown[3] = static_cast<double>(yaw);
    }
    int32_t receive(double x, float yaw, int64_t now, bool absolute = false) {
        const int32_t r = mrp_interp_receive(state.data(), x, 0, 0, yaw, std::nanf(""), shown[0], shown[1], shown[2],
                                             static_cast<float>(shown[3]), absolute ? 1 : 0, now);
        if (r == 1) shown[0] = x;
        return r;
    }
    double at(int64_t now) {
        CHECK(mrp_interp_sample(state.data(), now, shown) == 1);
        return shown[0];
    }
};

void test_interpolation() {
    Playback p;
    double out[5];
    CHECK(mrp_interp_sample(p.state.data(), 0, out) == 0 && mrp_interp_latest(p.state.data(), out) == 0);
    mrp_interp_config bad = kInterp;
    bad.period_ns = 0;
    CHECK(mrp_interp_init(out, &bad) == MRP_ERR_ARG);

    // Runs on briefly, then rests on the last snapshot.
    p.seed(0, 0, 0);
    p.receive(1, 0, 0);
    CHECK(p.at(kPeriod + kPeriod / 2) == 0.5);
    CHECK(p.at(2 * kPeriod) == 1);
    CHECK(p.at(2 * kPeriod + kPeriod / 4) == 1.25);
    CHECK(p.at(2 * kPeriod + kPeriod * 3 / 8) == 1.125);
    CHECK(p.at(4 * kPeriod) == 1);
    CHECK(p.at(400 * kPeriod) == 1);
    // At rest, the next segment starts at once, from where the copy is shown.
    p.shown[0] = 0.5;
    p.receive(1.5, 0, 500 * kPeriod);
    CHECK(p.at(500 * kPeriod) == 0.5);
    CHECK(p.at(500 * kPeriod + kPeriod / 2) == 1);

    // A burst plays out evenly, in half the time while two or more wait.
    Playback b;
    b.seed(0, 0, 0);
    for (int i = 1; i <= 4; i++) b.receive(i, 0, 0);
    CHECK(mrp_interp_latest(b.state.data(), out) == 1 && out[0] == 4);
    double last = 0;
    for (int64_t t = 0; t <= 4 * kPeriod; t += kPeriod / 10) {
        const double x = b.at(t);
        CHECK(x >= last && x - last <= 0.21);
        last = x;
    }
    CHECK(b.at(8 * kPeriod) == 4);
    // Far behind: the oldest are skipped, the newest never.
    for (int i = 5; i <= 40; i++) b.receive(i, 0, 8 * kPeriod);
    CHECK(b.at(100 * kPeriod) == 40);

    // An absolute pose near the copy slides, a far one jumps.
    CHECK(b.receive(43, 0, 101 * kPeriod, true) == 0);
    CHECK(b.at(101 * kPeriod) == 40);
    CHECK(b.receive(60, 0, 101 * kPeriod, true) == 1);
    CHECK(b.at(101 * kPeriod) == 60);

    // Yaw turns the short way, however many whole turns apart.
    for (float raw = -4000; raw <= 4000; raw += 37) {
        for (const float step : {-5.0f, 5.0f}) {
            Playback y;
            y.seed(0, std::fmod(raw, 360.0f), 0);
            y.receive(0, raw + step, 0);
            y.at(kPeriod + kPeriod / 2);
            CHECK(std::fabs(y.shown[3] - static_cast<double>(std::fmod(raw, 360.0f) + step / 2)) < 0.01);
        }
    }
}

// ── prediction ──────────────────────────────────────────────────────────────

void test_prediction() {
    CHECK(mrp_predict_create(0, 1, 1, 0) == nullptr);
    CHECK(mrp_predict_create(4, MRP_MAX_AXES + 1, 1, 0) == nullptr);
    mrp_predict* p = mrp_predict_create(8, 1, 1, 0.01);
    double here = 0;
    const auto walk = [&](double by) {
        here += by;
        return mrp_predict_push(p, &by, &here);
    };
    double server = 0;
    CHECK(mrp_predict_ack(p, 1, &server) == MRP_ERR_ARG);
    CHECK(walk(1) == 1 && walk(1) == 2 && walk(1) == 3 && walk(1) == 4);
    server = 1.005;
    CHECK(mrp_predict_ack(p, 1, &server) == MRP_ACK_MATCH);
    CHECK(mrp_predict_ack(p, 1, &server) == MRP_ACK_OLD);

    // The server did not allow the second step: back, and the third and fourth again from there.
    server = 1;
    CHECK(mrp_predict_ack(p, 2, &server) == MRP_ACK_REWIND);
    here = server;
    double command = 0;
    double before = 0;
    int replayed = 0;
    while (const int32_t n = mrp_predict_replay(p, &command, &before)) {
        CHECK(n == 3 + replayed && before == 3.0 + replayed);
        here += command;
        CHECK(mrp_predict_replayed(p, &here) == MRP_OK);
        replayed++;
    }
    CHECK(replayed == 2 && here == 3);
    CHECK(mrp_predict_replayed(p, &here) == MRP_ERR_ARG);
    server = 2;  // what the third is now predicted to be
    CHECK(mrp_predict_ack(p, 3, &server) == MRP_ACK_MATCH);

    // A state that was set, not predicted.
    CHECK(mrp_predict_reset(p) == MRP_OK);
    CHECK(mrp_predict_ack(p, 4, &server) == MRP_ACK_OLD);
    // An answer about a command long forgotten counts.
    for (int i = 0; i < 20; i++) walk(1);
    CHECK(mrp_predict_ack(p, 6, &server) == MRP_ACK_REWIND);
    CHECK(mrp_predict_replay(p, &command, &before) == 17);
    mrp_predict_destroy(p);
}

}  // namespace

int main() {
    test_arguments();
    test_spawns_carry_the_state();
    test_interest();
    test_deltas_do_not_drift();
    test_quiet_when_nothing_changes();
    test_lost_moves();
    test_common_texts();
    test_held_back_spawns();
    test_ids_used_again();
    test_small_packets();
    test_resend_heals_anything();
    test_resend_fields();
    test_two_viewers_and_a_rejoin();
    test_hostile_bytes();
    test_unknown_moves();
    test_interpolation();
    test_prediction();
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("replication ok");
    return 0;
}
