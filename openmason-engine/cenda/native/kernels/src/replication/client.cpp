// The client's half of Mason entity replication (mason/replication.h): a mirror of what the server
// told, and the list of what the host must do to its copies.

#include "common.hpp"

#include <algorithm>
#include <deque>
#include <iterator>

using namespace mason::replication;

namespace {

struct Entity {
    int32_t type = 0;
    Pose base;  // the last pose received: the next delta adds to it
    std::string spawn_data;
    Values values;
    bool announced = false;  // the host was given its spawn
    bool doubted = false;    // not spawned again yet by the resend being received
};

struct Event {
    int32_t kind;  // MRP_EVENT_*, never SPAWN: those are listed from `arrivals`
    int32_t id;
    int32_t field;
    Pose pose;
};

}  // namespace

struct mrp_client {
    Schema schema;
    std::map<int32_t, Entity> entities;
    std::deque<Event> events;         // about announced entities, and despawns
    std::vector<int32_t> arrivals;    // entities to announce, in the order they came
    std::vector<std::string> common;  // the MRP_FIELD_COMMON texts seen, by number - 1
    int64_t unknown_moves = 0;
    Bytes scratch;
};

namespace {

void set_field(mrp_client& c, int32_t id, Entity& e, size_t i, Value value) {
    e.values[i] = std::move(value);
    if (!e.announced) return;
    const auto field = static_cast<int32_t>(i);
    for (const Event& ev : c.events) {  // already listed: it is written with the value of then
        if (ev.kind == MRP_EVENT_FIELD && ev.id == id && ev.field == field) return;
    }
    c.events.push_back({MRP_EVENT_FIELD, id, field, {}});
}

// A field's value as it is on the wire.
Value get_value(mrp_client& c, Reader& in, const Field& f) {
    Value v;
    if (f.kind == MRP_INT) {
        v.number = in.signed_varint();
        return v;
    }
    const bool common = (f.flags & MRP_FIELD_COMMON) != 0;
    if (common) {
        const uint8_t number = in.get<uint8_t>();
        if (number != 0) {
            if (number > c.common.size()) {
                in.ok = false;
            } else {
                v.text = c.common[number - 1u];
            }
            return v;
        }
    }
    const uint64_t length = in.varint();
    if (length > MRP_MAX_TEXT) in.ok = false;
    if (in.ok) v.text = in.bytes(length);
    if (in.ok && common && c.common.size() < kMaxCommon && v.text.size() <= kMaxCommonBytes) c.common.push_back(v.text);
    return v;
}

uint32_t get_mask(Reader& in, const Type& type) {
    const uint64_t mask = in.varint();
    if (mask >> type.fields.size() != 0) in.ok = false;
    return in.ok ? static_cast<uint32_t>(mask) : 0;
}

void forget(mrp_client& c, std::map<int32_t, Entity>::iterator it) {
    const int32_t id = it->first;
    if (it->second.announced) {
        std::erase_if(c.events, [id](const Event& ev) { return ev.id == id && ev.kind != MRP_EVENT_DESPAWN; });
        c.events.push_back({MRP_EVENT_DESPAWN, id, 0, {}});
    } else {
        std::erase(c.arrivals, id);
    }
    c.entities.erase(it);
}

void spawn(mrp_client& c, Reader& in, int32_t id) {
    const int32_t type_id = in.id();
    const Pose pose = get_pose(in);
    const uint64_t length = in.varint();
    if (length > MRP_MAX_SPAWN) in.ok = false;
    const std::string_view data = in.ok ? in.bytes(length) : std::string_view{};
    const auto type = c.schema.find(type_id);
    if (!in.ok || type == c.schema.end()) {
        in.ok = false;
        return;
    }
    const std::vector<Field>& fields = type->second.fields;
    const uint32_t mask = get_mask(in, type->second);
    Values values(fields.size());
    for (size_t i = 0; i < fields.size() && in.ok; i++) {
        values[i] = (mask >> i & 1u) != 0 ? get_value(c, in, fields[i]) : fields[i].initial;
    }
    if (!in.ok) return;

    if (const auto known = c.entities.find(id); known != c.entities.end() && known->second.type != type_id) {
        forget(c, known);
    }
    const auto [it, added] = c.entities.try_emplace(id);
    Entity& e = it->second;
    e.base = pose;
    if (added) {
        e.type = type_id;
        e.values = std::move(values);
        c.arrivals.push_back(id);
    } else {  // sent again: the copy stays, and is told what it may have missed
        for (size_t i = 0; i < fields.size(); i++) {
            if ((mask >> i & 1u) != 0 || e.values[i] != values[i]) set_field(c, id, e, i, std::move(values[i]));
        }
    }
    e.spawn_data = data;
    e.doubted = false;
}

void moved(mrp_client& c, int32_t id, Entity& e, const Pose& to, int32_t kind) {
    e.base = to;
    if (e.announced) c.events.push_back({kind, id, 0, to});
}

void read_record(mrp_client& c, Reader& in) {
    const uint8_t kind = in.get<uint8_t>();
    if (kind == kResend) {
        c.common.clear();
        for (auto& [id, e] : c.entities) e.doubted = true;
        return;
    }
    if (kind == kResent) {
        for (auto it = c.entities.begin(); it != c.entities.end();) {
            const auto next = std::next(it);
            if (it->second.doubted) forget(c, it);
            it = next;
        }
        return;
    }
    const int32_t id = in.id();
    if (!in.ok) return;
    if (kind == kSpawn) {
        spawn(c, in, id);
        return;
    }
    const auto it = c.entities.find(id);
    Entity* e = it == c.entities.end() ? nullptr : &it->second;
    switch (kind) {
        case kDespawn:
            if (e != nullptr) forget(c, it);
            return;
        case kMove: {
            const auto delta = in.get<std::array<int16_t, 4>>();
            if (!in.ok) return;
            if (e == nullptr) {
                c.unknown_moves++;
                return;
            }
            Pose to = e->base;
            to.x += static_cast<double>(decode_move(delta[0]));
            to.y += static_cast<double>(decode_move(delta[1]));
            to.z += static_cast<double>(decode_move(delta[2]));
            to.yaw = decode_yaw(delta[3]);
            moved(c, id, *e, to, MRP_EVENT_MOVE);
            return;
        }
        case kAbsolute: {
            const Pose to = get_pose(in);
            if (!in.ok) return;
            if (e == nullptr) {
                c.unknown_moves++;
                return;
            }
            moved(c, id, *e, to, MRP_EVENT_ABSOLUTE);
            return;
        }
        case kFields: {
            // Which fields these are is known from the entity alone. The server only sends them to
            // viewers it told of it, so an unknown one means the stream is not whole.
            if (e == nullptr) {
                in.ok = false;
                return;
            }
            const std::vector<Field>& fields = c.schema.at(e->type).fields;
            const uint32_t mask = get_mask(in, c.schema.at(e->type));
            for (size_t i = 0; i < fields.size() && in.ok; i++) {
                if ((mask >> i & 1u) == 0) continue;
                Value v = get_value(c, in, fields[i]);
                if (in.ok) set_field(c, id, *e, i, std::move(v));
            }
            return;
        }
        default:
            in.ok = false;
    }
}

// ── events ──────────────────────────────────────────────────────────────────

void write_field(Bytes& out, const Type& type, const Values& values, size_t i) {
    put(out, static_cast<int32_t>(i));
    put(out, type.fields[i].kind);
    if (type.fields[i].kind == MRP_INT) {
        put(out, values[i].number);
    } else {
        put(out, static_cast<int32_t>(values[i].text.size()));
        put_bytes(out, values[i].text);
    }
}

void write_pose(Bytes& out, const Pose& p) {
    put(out, p.x);
    put(out, p.y);
    put(out, p.z);
    put(out, p.yaw);
}

void write_event(const mrp_client& c, Bytes& out, const Event& ev) {
    put(out, ev.kind);
    put(out, ev.id);
    if (ev.kind == MRP_EVENT_MOVE || ev.kind == MRP_EVENT_ABSOLUTE) {
        write_pose(out, ev.pose);
    } else if (ev.kind == MRP_EVENT_FIELD) {
        const Entity& e = c.entities.at(ev.id);
        write_field(out, c.schema.at(e.type), e.values, static_cast<size_t>(ev.field));
    }
}

void write_spawn(const mrp_client& c, Bytes& out, int32_t id, const Entity& e) {
    const Type& type = c.schema.at(e.type);
    put(out, static_cast<int32_t>(MRP_EVENT_SPAWN));
    put(out, id);
    put(out, e.type);
    write_pose(out, e.base);
    put(out, static_cast<int32_t>(e.spawn_data.size()));
    put_bytes(out, e.spawn_data);
    int32_t count = 0;
    for (size_t i = 0; i < e.values.size(); i++) count += e.values[i] != type.fields[i].initial ? 1 : 0;
    put(out, count);
    for (size_t i = 0; i < e.values.size(); i++) {
        if (e.values[i] != type.fields[i].initial) write_field(out, type, e.values, i);
    }
}

int32_t no_client() { return fail(MRP_ERR_ARG, "null client"); }

}  // namespace

mrp_client* mrp_client_create(const mrp_schema* schema) {
    clear_error();
    if (schema == nullptr) {
        fail(MRP_ERR_ARG, "null schema");
        return nullptr;
    }
    try {
        auto* c = new mrp_client;
        try {
            c->schema = schema->types;
        } catch (...) {
            delete c;
            throw;
        }
        return c;
    } catch (const std::bad_alloc&) {
        fail(MRP_ERR_ALLOC, "out of memory");
        return nullptr;
    }
}

void mrp_client_destroy(mrp_client* client) { delete client; }

int32_t mrp_client_clear(mrp_client* client) {
    return guarded([&] {
        if (client == nullptr) return no_client();
        client->entities.clear();
        client->events.clear();
        client->arrivals.clear();
        client->common.clear();
        client->unknown_moves = 0;
        return static_cast<int32_t>(MRP_OK);
    });
}

int32_t mrp_client_ingest(mrp_client* client, const void* data, int32_t bytes) {
    return guarded([&] {
        if (client == nullptr) return no_client();
        if (bytes < 0 || (data == nullptr && bytes > 0)) return fail(MRP_ERR_ARG, "null data");
        Reader in(data, bytes);
        while (in.more()) read_record(*client, in);
        return in.ok ? static_cast<int32_t>(MRP_OK) : fail(MRP_ERR_DATA, "not a replication stream of this schema");
    });
}

int32_t mrp_client_events(mrp_client* client, int32_t spawns, void* out, int32_t capacity) {
    return guarded([&] {
        if (client == nullptr) return no_client();
        if (out == nullptr || capacity <= 0) return fail(MRP_ERR_ARG, "no room for events");
        mrp_client& c = *client;
        auto* to = static_cast<uint8_t*>(out);
        int32_t written = 0;
        const auto fits = [&] {
            if (c.scratch.size() > static_cast<size_t>(capacity - written)) return false;
            std::memcpy(to + written, c.scratch.data(), c.scratch.size());
            written += static_cast<int32_t>(c.scratch.size());
            return true;
        };
        const auto full = [&] {
            return written > 0 ? written : fail(MRP_ERR_SPACE, "the next event does not fit");
        };
        // What happened to known entities first: a despawn comes before its id is used again.
        while (!c.events.empty()) {
            c.scratch.clear();
            write_event(c, c.scratch, c.events.front());
            if (!fits()) return full();
            c.events.pop_front();
        }
        size_t announced = 0;
        bool complete = true;
        while (spawns != 0 && announced < c.arrivals.size()) {
            const int32_t id = c.arrivals[announced];
            Entity& e = c.entities.at(id);
            c.scratch.clear();
            write_spawn(c, c.scratch, id, e);
            complete = fits();
            if (!complete) break;
            e.announced = true;
            announced++;
        }
        c.arrivals.erase(c.arrivals.begin(), c.arrivals.begin() + static_cast<std::ptrdiff_t>(announced));
        return complete ? written : full();
    });
}

int32_t mrp_client_defer(mrp_client* client, int32_t id) {
    return guarded([&] {
        if (client == nullptr) return no_client();
        const auto it = client->entities.find(id);
        if (it == client->entities.end() || !it->second.announced) return static_cast<int32_t>(MRP_OK);
        client->arrivals.push_back(id);
        it->second.announced = false;
        std::erase_if(client->events, [id](const Event& ev) { return ev.id == id && ev.kind != MRP_EVENT_DESPAWN; });
        return static_cast<int32_t>(MRP_OK);
    });
}

int64_t mrp_client_unknown_moves(const mrp_client* client) { return client == nullptr ? 0 : client->unknown_moves; }
