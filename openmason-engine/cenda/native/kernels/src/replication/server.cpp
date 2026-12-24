// The server's half of Mason entity replication (mason/replication.h): who is told of which entity,
// and what changed since they were last told.

#include "common.hpp"

#include <algorithm>
#include <unordered_map>

using namespace mason::replication;

namespace {

// What a viewer is due besides the changes of the tick, in the order it happened.
struct Due {
    Record kind;
    int32_t id;
    uint32_t fields;  // kFields
};

constexpr int32_t kNobody = -1;  // Due::id of kResend and kResent

// Bytes waiting to be taken, and where each record ends.
struct Stream {
    Bytes bytes;
    std::vector<size_t> ends;
    size_t taken = 0;       // bytes
    size_t next_end = 0;    // index into ends

    void close_record() { ends.push_back(bytes.size()); }
    [[nodiscard]] bool empty() const { return next_end == ends.size(); }
    void clear() {
        bytes.clear();
        ends.clear();
        taken = 0;
        next_end = 0;
    }
};

struct Viewer {
    int32_t id = 0;
    int64_t cell_x = 0, cell_z = 0;
    int32_t range = -1;

    // Where its interest was last judged from: unless that changed, only entities that entered
    // another cell need judging again.
    bool judged = false;
    int64_t judged_x = 0, judged_z = 0;
    int32_t judged_range = 0;

    std::vector<Due> due;
    Stream reliable, droppable;
    std::unordered_map<std::string, uint8_t> common;  // MRP_FIELD_COMMON texts its client knows
};

struct Link {
    Viewer* viewer;
    uint64_t spawned;  // the emit its spawn was written in
};

struct Entity {
    int32_t type = 0;
    // The pose every viewer was told: deltas add to it exactly as they do at the other end.
    Pose base;
    int64_t cell_x = 0, cell_z = 0;
    int32_t since_absolute = 0;  // ticks
    Values values;
    std::vector<Link> links;
    std::string spawn_data;
    bool wanted = false;
    int32_t staged = -1;  // its entry in the tick's updates

    [[nodiscard]] Link* link(const Viewer* v) {
        for (Link& l : links) {
            if (l.viewer == v) return &l;
        }
        return nullptr;
    }
};

struct Update {
    int32_t id;
    Pose before;       // the base when the tick began
    uint32_t changed;  // fields
    Record motion;     // kMove, kAbsolute, or kFields for none
    std::array<int16_t, 4> delta;
};

struct State {
    int32_t id;
    int32_t type;
    Pose pose;
    Values values;
};

}  // namespace

struct mrp_server {
    Schema schema;
    mrp_config config{};
    std::map<int32_t, Entity> entities;
    std::map<int32_t, Viewer> viewers;
    std::vector<int32_t> crossed;  // entered another cell since the last tick
    std::vector<Update> updates;   // of the last tick, not written yet
    std::vector<int32_t> wanted;   // spawn data to ask the host for
    std::vector<int32_t> asked;    // and asked for, until the next emit
    std::vector<int32_t> moved;    // sent as deltas by the last emit
    uint64_t emits = 0;
    State scratch{};
};

namespace {

int64_t cell_of(const mrp_server& s, double v) {
    if (!std::isfinite(v)) return 0;
    return static_cast<int64_t>(std::fmin(std::fmax(std::floor(v / s.config.cell_size), -1.0e15), 1.0e15));
}

bool set_cell(const mrp_server& s, Entity& e) {
    const int64_t x = cell_of(s, e.base.x);
    const int64_t z = cell_of(s, e.base.z);
    if (x == e.cell_x && z == e.cell_z) return false;
    e.cell_x = x;
    e.cell_z = z;
    return true;
}

// ── interest ────────────────────────────────────────────────────────────────

void owe_spawn(mrp_server& s, Viewer& v, int32_t id, Entity& e) {
    v.due.push_back({kSpawn, id, 0});
    if (!e.wanted) {
        e.wanted = true;
        s.wanted.push_back(id);
    }
}

// The entity is gone for this viewer: whatever it was due about it is pointless now.
void owe_despawn(Viewer& v, int32_t id) {
    std::erase_if(v.due, [id](const Due& d) { return d.id == id; });
    v.due.push_back({kDespawn, id, 0});
}

void judge(mrp_server& s, Viewer& v, int32_t id, Entity& e) {
    const int64_t distance = std::max(std::abs(e.cell_x - v.cell_x), std::abs(e.cell_z - v.cell_z));
    if (const Link* link = e.link(&v); link != nullptr) {
        if (distance > static_cast<int64_t>(v.range) + s.config.exit_margin) {
            e.links.erase(e.links.begin() + (link - e.links.data()));
            owe_despawn(v, id);
        }
    } else if (distance <= v.range) {
        e.links.push_back({&v, 0});
        owe_spawn(s, v, id, e);
    }
}

void judge_all(mrp_server& s, Viewer& v) {
    if (v.range < 0) return;
    v.judged = true;
    v.judged_x = v.cell_x;
    v.judged_z = v.cell_z;
    v.judged_range = v.range;
    for (auto& [id, e] : s.entities) judge(s, v, id, e);
}

void judge_changes(mrp_server& s, Viewer& v) {
    if (v.range < 0) return;
    if (!v.judged || v.judged_x != v.cell_x || v.judged_z != v.cell_z || v.judged_range != v.range) {
        judge_all(s, v);
        return;
    }
    for (const int32_t id : s.crossed) {
        if (const auto it = s.entities.find(id); it != s.entities.end()) judge(s, v, id, it->second);
    }
}

void forget_links(mrp_server& s, const Viewer& v) {
    for (auto& [id, e] : s.entities) {
        std::erase_if(e.links, [&v](const Link& l) { return l.viewer == &v; });
    }
}

// ── the host's states ───────────────────────────────────────────────────────

// Reads the next state into s.scratch; null when it is one, else what is wrong with it.
const char* read_state(mrp_server& s, Reader& in) {
    State& out = s.scratch;
    out.id = in.get<int32_t>();
    out.type = in.get<int32_t>();
    out.pose.x = in.get<double>();
    out.pose.y = in.get<double>();
    out.pose.z = in.get<double>();
    out.pose.yaw = in.get<float>();
    const auto type = s.schema.find(out.type);
    if (!in.ok || out.id < 0 || type == s.schema.end()) return "a state of an unregistered type, or a cut one";
    out.values.resize(type->second.fields.size());
    for (size_t i = 0; i < out.values.size(); i++) {
        Value& value = out.values[i];
        if (type->second.fields[i].kind == MRP_INT) {
            value.number = in.get<int64_t>();
            value.text.clear();
        } else {
            const int32_t length = in.get<int32_t>();
            if (length < 0 || length > MRP_MAX_TEXT) return "a text field is too long";
            value.number = 0;
            value.text = in.bytes(static_cast<uint64_t>(length));
        }
    }
    return in.ok ? nullptr : "a state is cut";
}

// Nothing below the thresholds, a delta when it fits, the absolute pose on a jump and every resync_ticks.
void move(mrp_server& s, Entity& e, const Pose& to, Update& u) {
    const mrp_config& c = s.config;
    const auto dx = static_cast<float>(to.x - e.base.x);
    const auto dy = static_cast<float>(to.y - e.base.y);
    const auto dz = static_cast<float>(to.z - e.base.z);
    // The base may be whole turns away from a yaw that is never wrapped.
    const float turn =
        std::fabs(std::fmod(std::fmod(to.yaw - e.base.yaw, 360.0f) + 540.0f, 360.0f) - 180.0f);
    const int32_t since = e.since_absolute + 1;
    const bool due = since >= c.resync_ticks;
    const bool moved = std::fabs(dx) >= c.min_move || std::fabs(dy) >= c.min_move || std::fabs(dz) >= c.min_move ||
                       turn >= c.min_yaw;
    if (!moved && !due) {
        e.since_absolute = since;
        return;
    }
    if (!due && std::fabs(dx) <= kMaxMove && std::fabs(dy) <= kMaxMove && std::fabs(dz) <= kMaxMove) {
        u.motion = kMove;
        u.delta = {encode_move(dx), encode_move(dy), encode_move(dz), encode_yaw(to.yaw)};
        e.base.x += static_cast<double>(decode_move(u.delta[0]));
        e.base.y += static_cast<double>(decode_move(u.delta[1]));
        e.base.z += static_cast<double>(decode_move(u.delta[2]));
        e.base.yaw = decode_yaw(u.delta[3]);
        e.since_absolute = since;
    } else {
        u.motion = kAbsolute;
        e.base = to;
        e.since_absolute = 0;
    }
}

// ── writing ─────────────────────────────────────────────────────────────────

void begin_record(Stream& out, Record kind, int32_t id) {
    out.bytes.push_back(kind);
    put_varint(out.bytes, static_cast<uint64_t>(id));
}

void put_values(Viewer& v, const Type& type, const Values& values, uint32_t mask) {
    Bytes& out = v.reliable.bytes;
    put_varint(out, mask);
    for (size_t i = 0; i < values.size(); i++) {
        if ((mask >> i & 1u) == 0) continue;
        const Field& f = type.fields[i];
        const std::string& text = values[i].text;
        if (f.kind == MRP_INT) {
            put_signed(out, values[i].number);
            continue;
        }
        if ((f.flags & MRP_FIELD_COMMON) != 0) {
            if (const auto it = v.common.find(text); it != v.common.end()) {
                out.push_back(it->second);
                continue;
            }
            out.push_back(0);
            if (v.common.size() < kMaxCommon && text.size() <= kMaxCommonBytes) {
                const auto number = static_cast<uint8_t>(v.common.size() + 1);
                v.common.emplace(text, number);
            }
        }
        put_varint(out, text.size());
        put_bytes(out, text);
    }
}

void write_spawn(mrp_server& s, Viewer& v, int32_t id, Entity& e) {
    const Type& type = s.schema.at(e.type);
    Link* link = e.link(&v);
    if (link == nullptr) return;
    link->spawned = s.emits;
    uint32_t mask = 0;
    for (size_t i = 0; i < e.values.size(); i++) {
        if (e.values[i] != type.fields[i].initial) mask |= 1u << i;
    }
    begin_record(v.reliable, kSpawn, id);
    put_varint(v.reliable.bytes, static_cast<uint64_t>(e.type));
    // Before this tick's move, which follows like everybody else's.
    put_pose(v.reliable.bytes, e.staged >= 0 ? s.updates[static_cast<size_t>(e.staged)].before : e.base);
    put_varint(v.reliable.bytes, e.spawn_data.size());
    put_bytes(v.reliable.bytes, e.spawn_data);
    put_values(v, type, e.values, mask);
    v.reliable.close_record();
}

void write_fields(mrp_server& s, Viewer& v, int32_t id, const Entity& e, uint32_t mask) {
    if (mask == 0) return;
    begin_record(v.reliable, kFields, id);
    put_values(v, s.schema.at(e.type), e.values, mask);
    v.reliable.close_record();
}

void write_due(mrp_server& s, Viewer& v) {
    for (const Due& d : v.due) {
        if (d.kind == kResend || d.kind == kResent) {
            if (d.kind == kResend) v.common.clear();
            v.reliable.bytes.push_back(d.kind);
            v.reliable.close_record();
            continue;
        }
        if (d.kind == kDespawn) {
            begin_record(v.reliable, kDespawn, d.id);
            v.reliable.close_record();
            continue;
        }
        const auto it = s.entities.find(d.id);
        if (it == s.entities.end()) continue;
        if (d.kind == kSpawn) {
            write_spawn(s, v, d.id, it->second);
        } else {
            write_fields(s, v, d.id, it->second, d.fields);
        }
    }
    v.due.clear();
}

void write_update(mrp_server& s, const Update& u, Entity& e) {
    const uint32_t resync = u.motion == kAbsolute ? s.schema.at(e.type).resync : 0;
    for (const Link& l : e.links) {
        Viewer& v = *l.viewer;
        // A spawn written just now carries the fields as they are.
        if (l.spawned != s.emits) write_fields(s, v, u.id, e, u.changed | resync);
        if (u.motion == kMove) {
            begin_record(v.droppable, kMove, u.id);
            for (const int16_t d : u.delta) put(v.droppable.bytes, d);
            v.droppable.close_record();
        } else if (u.motion == kAbsolute) {
            begin_record(v.reliable, kAbsolute, u.id);
            put_pose(v.reliable.bytes, e.base);
            v.reliable.close_record();
        }
    }
    if (u.motion == kMove && !e.links.empty()) s.moved.push_back(u.id);
}

int32_t emit(mrp_server& s) {
    s.emits++;
    s.moved.clear();
    for (auto& [id, v] : s.viewers) write_due(s, v);
    for (const Update& u : s.updates) {
        const auto it = s.entities.find(u.id);
        if (it == s.entities.end()) continue;
        it->second.staged = -1;
        write_update(s, u, it->second);
    }
    s.updates.clear();
    for (std::vector<int32_t>* ids : {&s.wanted, &s.asked}) {
        for (const int32_t id : *ids) {
            if (const auto it = s.entities.find(id); it != s.entities.end()) {
                it->second.wanted = false;
                it->second.spawn_data.clear();
            }
        }
        ids->clear();
    }
    int32_t waiting = 0;
    for (const auto& [id, v] : s.viewers) waiting += v.reliable.empty() && v.droppable.empty() ? 0 : 1;
    return waiting;
}

Viewer* find_viewer(mrp_server* s, int32_t id) {
    const auto it = s->viewers.find(id);
    return it == s->viewers.end() ? nullptr : &it->second;
}

int32_t no_server() { return fail(MRP_ERR_ARG, "null server"); }
int32_t no_viewer() { return fail(MRP_ERR_ARG, "unknown viewer"); }

}  // namespace

mrp_server* mrp_server_create(const mrp_schema* schema, const mrp_config* config) {
    clear_error();
    if (schema == nullptr || config == nullptr || !(config->cell_size > 0) || !std::isfinite(config->cell_size) ||
        config->exit_margin < 0 || config->resync_ticks < 1 || config->dropped_ticks < 0 || !(config->min_move >= 0) ||
        !(config->min_yaw >= 0)) {
        fail(MRP_ERR_ARG, "a server needs a schema, a cell size > 0 and thresholds >= 0");
        return nullptr;
    }
    try {
        auto* s = new mrp_server;
        try {
            s->schema = schema->types;
        } catch (...) {
            delete s;
            throw;
        }
        s->config = *config;
        return s;
    } catch (const std::bad_alloc&) {
        fail(MRP_ERR_ALLOC, "out of memory");
        return nullptr;
    }
}

void mrp_server_destroy(mrp_server* server) { delete server; }

int32_t mrp_server_clear(mrp_server* server) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        server->entities.clear();
        server->viewers.clear();
        server->crossed.clear();
        server->updates.clear();
        server->wanted.clear();
        server->asked.clear();
        server->moved.clear();
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_viewer(mrp_server* server, int32_t viewer, double x, double z, int32_t range) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        Viewer& v = server->viewers[viewer];
        v.id = viewer;
        v.cell_x = cell_of(*server, x);
        v.cell_z = cell_of(*server, z);
        v.range = range;
        if (range < 0) v.judged = false;
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_viewer_reset(mrp_server* server, int32_t viewer) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        Viewer* v = find_viewer(server, viewer);
        if (v == nullptr) return no_viewer();
        forget_links(*server, *v);
        v->due.clear();
        v->reliable.clear();
        v->droppable.clear();
        v->common.clear();
        v->judged = false;
        judge_all(*server, *v);
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_viewer_resend(mrp_server* server, int32_t viewer) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        Viewer* v = find_viewer(server, viewer);
        if (v == nullptr) return no_viewer();
        v->due.clear();  // all of it is part of what follows
        v->due.push_back({kResend, kNobody, 0});
        for (auto& [id, e] : server->entities) {
            if (e.link(v) != nullptr) owe_spawn(*server, *v, id, e);
        }
        v->due.push_back({kResent, kNobody, 0});
        judge_all(*server, *v);
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_viewer_remove(mrp_server* server, int32_t viewer) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (const Viewer* v = find_viewer(server, viewer); v != nullptr) {
            forget_links(*server, *v);
            server->viewers.erase(viewer);
        }
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_track(mrp_server* server, const void* states, int32_t bytes) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (states == nullptr && bytes > 0) return fail(MRP_ERR_ARG, "null states");
        Reader in(states, bytes);
        while (in.more()) {
            if (const char* wrong = read_state(*server, in); wrong != nullptr) return fail(MRP_ERR_ARG, wrong);
            const State& state = server->scratch;
            const auto [it, added] = server->entities.try_emplace(state.id);
            if (!added) continue;
            Entity& e = it->second;
            e.type = state.type;
            if (finite(state.pose)) e.base = state.pose;
            e.values = state.values;
            set_cell(*server, e);
            for (auto& [id, v] : server->viewers) {
                if (v.range >= 0) judge(*server, v, state.id, e);
            }
        }
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_tick(mrp_server* server, const void* states, int32_t bytes) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (states == nullptr && bytes > 0) return fail(MRP_ERR_ARG, "null states");
        mrp_server& s = *server;
        if (!s.updates.empty()) emit(s);  // the last tick was not written
        // Interest on where things were told to be, before anything moves: an entity coming into view
        // is spawned there and then moves like everybody else's.
        for (auto& [id, v] : s.viewers) judge_changes(s, v);
        s.crossed.clear();

        Reader in(states, bytes);
        while (in.more()) {
            if (const char* wrong = read_state(s, in); wrong != nullptr) return fail(MRP_ERR_ARG, wrong);
            State& state = s.scratch;
            const auto it = s.entities.find(state.id);
            if (it == s.entities.end() || it->second.type != state.type || it->second.staged >= 0) continue;
            Entity& e = it->second;
            Update u{state.id, e.base, 0, kFields, {}};
            for (size_t i = 0; i < e.values.size(); i++) {
                if (e.values[i] == state.values[i]) continue;
                u.changed |= 1u << i;
                std::swap(e.values[i], state.values[i]);
            }
            if (finite(state.pose)) move(s, e, state.pose, u);
            if (u.motion != kFields && set_cell(s, e)) s.crossed.push_back(state.id);
            if (u.changed == 0 && u.motion == kFields) continue;
            e.staged = static_cast<int32_t>(s.updates.size());
            s.updates.push_back(u);
        }
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_untrack(mrp_server* server, int32_t id) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        const auto it = server->entities.find(id);
        if (it == server->entities.end()) return static_cast<int32_t>(MRP_OK);
        for (const Link& l : it->second.links) owe_despawn(*l.viewer, id);
        server->entities.erase(it);
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_resend_fields(mrp_server* server, int32_t viewer, int32_t id, uint32_t fields) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        Viewer* v = find_viewer(server, viewer);
        const auto it = server->entities.find(id);
        if (v == nullptr || it == server->entities.end() || it->second.link(v) == nullptr) {
            return static_cast<int32_t>(MRP_OK);
        }
        fields &= (1u << it->second.values.size()) - 1u;
        if (fields != 0) v->due.push_back({kFields, id, fields});
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_wanted(mrp_server* server, int32_t* ids, int32_t capacity) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (ids == nullptr || capacity <= 0) return fail(MRP_ERR_ARG, "no room for ids");
        int32_t n = 0;
        while (n < capacity && !server->wanted.empty()) {
            const int32_t id = server->wanted.back();
            server->wanted.pop_back();
            if (!server->entities.contains(id)) continue;
            server->asked.push_back(id);
            ids[n++] = id;
        }
        return n;
    });
}

int32_t mrp_server_spawn_data(mrp_server* server, int32_t id, const void* data, int32_t bytes) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (bytes < 0 || bytes > MRP_MAX_SPAWN || (data == nullptr && bytes > 0)) {
            return fail(MRP_ERR_ARG, "spawn data is limited to 16384 bytes");
        }
        const auto it = server->entities.find(id);
        if (it == server->entities.end() || !it->second.wanted) return static_cast<int32_t>(MRP_OK);
        it->second.spawn_data.assign(static_cast<const char*>(data), static_cast<size_t>(bytes));
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_server_emit(mrp_server* server) {
    return guarded([&] { return server == nullptr ? no_server() : emit(*server); });
}

int32_t mrp_server_outgoing(mrp_server* server, int32_t* viewers, int32_t capacity) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (viewers == nullptr && capacity > 0) return fail(MRP_ERR_ARG, "null viewers");
        int32_t n = 0;
        for (const auto& [id, v] : server->viewers) {
            if (v.reliable.empty() && v.droppable.empty()) continue;
            if (n < capacity) viewers[n] = id;
            n++;
        }
        return n;
    });
}

int32_t mrp_server_take(mrp_server* server, int32_t viewer, int32_t droppable, void* out, int32_t capacity) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        if (out == nullptr || capacity <= 0) return fail(MRP_ERR_ARG, "no room for a packet");
        Viewer* v = find_viewer(server, viewer);
        if (v == nullptr) return no_viewer();
        Stream& stream = droppable != 0 ? v->droppable : v->reliable;
        if (stream.empty()) return 0;
        const size_t limit = stream.taken + static_cast<size_t>(capacity);
        const auto first = stream.ends.begin() + static_cast<std::ptrdiff_t>(stream.next_end);
        const auto past = std::upper_bound(first, stream.ends.end(), limit);
        if (past == first) return fail(MRP_ERR_SPACE, "the next record does not fit");
        const size_t end = *(past - 1);
        const size_t n = end - stream.taken;
        std::memcpy(out, stream.bytes.data() + stream.taken, n);
        stream.taken = end;
        stream.next_end = static_cast<size_t>(past - stream.ends.begin());
        if (stream.empty()) stream.clear();
        return static_cast<int32_t>(n);
    });
}

int32_t mrp_server_dropped(mrp_server* server, int32_t viewer) {
    return guarded([&] {
        if (server == nullptr) return no_server();
        const Viewer* v = find_viewer(server, viewer);
        if (v == nullptr) return no_viewer();
        // Not next tick: a connection that stays backed up would then get a reliable pose per tick.
        const int32_t since = server->config.resync_ticks - server->config.dropped_ticks;
        for (const int32_t id : server->moved) {
            const auto it = server->entities.find(id);
            if (it == server->entities.end() || it->second.link(v) == nullptr) continue;
            it->second.since_absolute = std::max(it->second.since_absolute, since);
        }
        return static_cast<int32_t>(MRP_OK);
    });
}
