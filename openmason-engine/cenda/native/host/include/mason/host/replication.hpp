// What a server tells each player about the world's entities and what a client makes of it, over mason/replication.h: spawns and
// despawns as they come into view and leave it, moves as small deltas, fields when they change.
//
//     mason::host::ReplicationSchema schema;             // the same at both ends, so part of the game's protocol version
//     schema.type(MOB, {Field::text("idle").of_few_values().resynced(), Field::integer(100)});
//
//     mason::host::ReplicationServer server(schema, {.cell_size = 16, .exit_margin = 2, ...});
//     for (player : players) server.viewer(player.id, player.x, player.z, cells);           // once a tick
//     auto& states = server.states();
//     for (mob : mobs) states.entity(mob.id, MOB, mob.x, mob.y, mob.z, mob.yaw).text(mob.clip).integer(mob.health);
//     server.tick();
//     server.flush(host);                                // host: sends the packets and says what a copy is made from
//
//     mason::host::ReplicationClient client(schema);
//     client.receive(packet, listener);                  // listener: keeps the copies
//
// Between ticks track, untrack, reset_viewer, resend_to and resend_field say what happened; the flush after them sends it at once.
//
// THREADS. A server may be used from any thread, but filled states and the track or tick they are for belong together: a host
// with several threads holds a lock of its own around such a pair. Its ReplicationHost is called under the server's lock and may
// use the server. A client's receive and update belong to one thread, the rest may be called from any.
#pragma once

#include "mason/host/error.hpp"
#include "mason/host/packet_buffer.hpp"
#include "mason/replication.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::host {

// Some entity updates on their way from a server to a client. The game registers it among its packets.
struct ReplicationPacket {
    static constexpr int32_t most_bytes = MRP_MAX_RECORD;

    std::vector<uint8_t> data;

    static void encode(PacketBuffer& out, const ReplicationPacket& p) { out.bytes(p.data, most_bytes); }
    static ReplicationPacket decode(PacketBuffer& in) { return {in.read_bytes(most_bytes)}; }
};

namespace detail {

inline int32_t check_replication(int32_t result) {
    if (result < 0) throw Error(std::string("replication: ") + mrp_last_error());
    return result;
}

}  // namespace detail

// What is replicated about an entity beyond where it is: per type a list of fields, each with the value a fresh copy starts at.
class ReplicationSchema {
public:
    // One replicated value. Fields are numbered in the order of their type's list, from 0.
    struct Field {
        bool is_text = false;
        int64_t default_integer = 0;
        std::string default_text = {};
        bool common = false;
        bool resync = false;

        // A whole number; the host packs whatever it means into it.
        static Field integer(int64_t initial) {
            Field f;
            f.default_integer = initial;
            return f;
        }

        // A text of at most MRP_MAX_TEXT bytes.
        static Field text(std::string initial) {
            Field f;
            f.is_text = true;
            f.default_text = std::move(initial);
            return f;
        }

        // Has few different values (a clip's name): each is sent once per connection, then as one byte.
        Field of_few_values() const {
            Field f = *this;
            f.common = true;
            return f;
        }

        // Sent again with every absolute pose, so that a copy that strayed by itself is put right.
        Field resynced() const {
            Field f = *this;
            f.resync = true;
            return f;
        }
    };

    // Registers an entity type (>= 0) with at most MRP_MAX_FIELDS fields. Throws Error when it is taken.
    ReplicationSchema& type(int32_t type, std::vector<Field> fields = {}) {
        if (!types_.try_emplace(type, std::move(fields)).second) {
            throw Error("entity type " + std::to_string(type) + " is already registered");
        }
        return *this;
    }

    const std::vector<Field>& fields(int32_t type) const {
        const auto found = types_.find(type);
        if (found == types_.end()) throw Error("entity type " + std::to_string(type) + " is not registered");
        return found->second;
    }

private:
    friend class ReplicationServer;
    friend class ReplicationClient;

    struct Destroy {
        void operator()(mrp_schema* s) const { mrp_schema_destroy(s); }
    };

    // For as long as a server or client is being made, which takes a copy.
    std::unique_ptr<mrp_schema, Destroy> native() const {
        std::unique_ptr<mrp_schema, Destroy> schema(mrp_schema_create());
        if (!schema) throw Error("replication: out of memory");
        for (const auto& [number, fields] : types_) {
            std::vector<mrp_field> out;
            for (const Field& f : fields) {
                mrp_field field{};
                field.kind = f.is_text ? MRP_TEXT : MRP_INT;
                field.flags = (f.resync ? MRP_FIELD_RESYNC : 0) | (f.common ? MRP_FIELD_COMMON : 0);
                field.default_int = f.default_integer;
                field.default_text = f.default_text.c_str();
                out.push_back(field);
            }
            detail::check_replication(mrp_schema_type(schema.get(), number, out.data(), static_cast<int32_t>(out.size())));
        }
        return schema;
    }

    std::map<int32_t, std::vector<Field>> types_;
};

struct ReplicationSettings {
    double cell_size = 16;      // edge of the square cells distances are measured in, world units
    int32_t exit_margin = 0;    // how many cells beyond its range a viewer still keeps an entity
    int32_t resync_ticks = 1;   // every entity's absolute pose is sent at least this often
    int32_t dropped_ticks = 1;  // and at most this long after a move was lost
    float min_move = 0;         // a smaller move on every axis is not sent
    float min_yaw = 0;          // nor a smaller turn, degrees
};

// What a ReplicationServer needs while it sends.
class ReplicationHost {
public:
    virtual ~ReplicationHost() = default;
    // What a copy of the entity is made from, besides its type and fields; at most MRP_MAX_SPAWN bytes of UTF-8.
    virtual std::string spawn_data(int32_t id) = 0;
    // Sends to a viewer, in order, and says whether it was sent. droppable: it may be left out when the connection is backed up.
    virtual bool send(int32_t viewer, ReplicationPacket packet, bool droppable) = 0;
};

// Tells every viewer (player) about the entities around it.
class ReplicationServer {
public:
    // Entity states on their way to track or tick, in one piece of memory that is used again.
    class States {
    public:
        // Begins an entity; its fields follow in the schema's order, all of them.
        States& entity(int32_t id, int32_t type, double x, double y, double z, float yaw) {
            complete();
            fields_ = &schema_.fields(type);
            field_ = 0;
            put(id);
            put(type);
            put(x);
            put(y);
            put(z);
            put(yaw);
            return *this;
        }

        States& integer(int64_t value) {
            next(false);
            put(value);
            return *this;
        }

        States& text(std::string_view value) {
            next(true);
            if (value.size() > MRP_MAX_TEXT) {
                throw Error("a replicated text is " + std::to_string(value.size()) + " bytes, the most is " + std::to_string(MRP_MAX_TEXT));
            }
            put(static_cast<int32_t>(value.size()));
            bytes_.insert(bytes_.end(), value.begin(), value.end());
            return *this;
        }

    private:
        friend class ReplicationServer;
        explicit States(const ReplicationSchema& schema) : schema_(schema) {}

        template <class T>
        void put(T value) {
            const size_t at = bytes_.size();
            bytes_.resize(at + sizeof value);
            std::memcpy(bytes_.data() + at, &value, sizeof value);
        }

        size_t count() const { return fields_ != nullptr ? fields_->size() : 0; }

        void next(bool text) {
            if (field_ >= count() || (*fields_)[field_].is_text != text) {
                throw Error("field " + std::to_string(field_) + " of the schema is not " + (text ? "a text" : "an integer"));
            }
            field_++;
        }

        void complete() const {
            if (field_ < count()) throw Error("field " + std::to_string(field_) + " of the last entity is missing");
        }

        void clear() {
            bytes_.clear();
            fields_ = nullptr;
            field_ = 0;
        }

        const ReplicationSchema& schema_;
        std::vector<char> bytes_;
        const std::vector<ReplicationSchema::Field>* fields_ = nullptr;
        size_t field_ = 0;
    };

    ReplicationServer(ReplicationSchema schema, const ReplicationSettings& settings) : schema_(std::move(schema)), packet_(MRP_MAX_RECORD) {
        mrp_config config{};
        config.cell_size = settings.cell_size;
        config.exit_margin = settings.exit_margin;
        config.resync_ticks = settings.resync_ticks;
        config.dropped_ticks = settings.dropped_ticks;
        config.min_move = settings.min_move;
        config.min_yaw = settings.min_yaw;
        server_.reset(mrp_server_create(schema_.native().get(), &config));
        if (!server_) throw Error(std::string("replication: ") + mrp_last_error());
    }

    ReplicationServer(const ReplicationServer&) = delete;
    ReplicationServer& operator=(const ReplicationServer&) = delete;

    // The states to fill for the next track or tick, empty.
    States& states() {
        states_.clear();
        return states_;
    }

    // Forgets every entity and viewer.
    void clear() {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_clear(server_.get()));
    }

    // Where a viewer looks from and how many cells far; a negative range: it is told nothing for now.
    void viewer(int32_t viewer, double x, double z, int32_t range) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_viewer(server_.get(), viewer, x, z, range));
    }

    // The viewer's client starts empty: it is told everything in range. Call `viewer` first.
    void reset_viewer(int32_t viewer) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_viewer_reset(server_.get(), viewer));
    }

    // The viewer's client lost track: it is told everything again and drops whatever is not part of that.
    void resend_to(int32_t viewer) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_viewer_resend(server_.get(), viewer));
    }

    void remove_viewer(int32_t viewer) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_viewer_remove(server_.get(), viewer));
    }

    // The entities in `states` are new. Ones that are known already are left as they are.
    void track() { push(mrp_server_track); }

    // One step of the world: `states` holds every entity that may have changed.
    void tick() { push(mrp_server_tick); }

    // The entity is gone.
    void untrack(int32_t id) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_untrack(server_.get(), id));
    }

    // Tells one viewer a field's current value again, to undo what its client predicted.
    void resend_field(int32_t viewer, int32_t id, int32_t field) {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_server_resend_fields(server_.get(), viewer, id, uint32_t{1} << (field & 31)));
    }

    // Sends everything due.
    void flush(ReplicationHost& host) {
        const std::lock_guard lock(mutex_);
        std::array<int32_t, 256> ids{};
        for (int32_t n = 0; (n = detail::check_replication(mrp_server_wanted(server_.get(), ids.data(), static_cast<int32_t>(ids.size())))) > 0;) {
            for (int32_t i = 0; i < n; i++) spawn_data(ids[static_cast<size_t>(i)], host);
        }
        const int32_t due = detail::check_replication(mrp_server_emit(server_.get()));
        if (due == 0) return;
        std::vector<int32_t> viewers(static_cast<size_t>(due));
        const int32_t n = detail::check_replication(mrp_server_outgoing(server_.get(), viewers.data(), due));
        viewers.resize(static_cast<size_t>(std::min(n, due)));
        for (const int32_t viewer : viewers) {
            while (std::optional<ReplicationPacket> p = take(viewer, false)) host.send(viewer, *std::move(p), false);
            bool lost = false;
            while (std::optional<ReplicationPacket> p = take(viewer, true)) lost |= !host.send(viewer, *std::move(p), true);
            if (lost) detail::check_replication(mrp_server_dropped(server_.get(), viewer));
        }
    }

private:
    struct Destroy {
        void operator()(mrp_server* s) const { mrp_server_destroy(s); }
    };

    void push(int32_t (*into)(mrp_server*, const void*, int32_t)) {
        const std::lock_guard lock(mutex_);
        states_.complete();
        if (states_.bytes_.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) throw Error("too many entity states at once");
        // They are used up, whatever comes of it.
        const struct Done {
            States& states;
            ~Done() { states.clear(); }
        } done{states_};
        detail::check_replication(into(server_.get(), states_.bytes_.data(), static_cast<int32_t>(states_.bytes_.size())));
    }

    void spawn_data(int32_t id, ReplicationHost& host) {
        const std::string data = host.spawn_data(id);
        if (data.size() > MRP_MAX_SPAWN) {
            throw Error("the spawn data of entity " + std::to_string(id) + " is " + std::to_string(data.size()) + " bytes, the most is "
                        + std::to_string(MRP_MAX_SPAWN));
        }
        detail::check_replication(mrp_server_spawn_data(server_.get(), id, data.data(), static_cast<int32_t>(data.size())));
    }

    std::optional<ReplicationPacket> take(int32_t viewer, bool droppable) {
        const int32_t n = detail::check_replication(
            mrp_server_take(server_.get(), viewer, droppable ? 1 : 0, packet_.data(), static_cast<int32_t>(packet_.size())));
        if (n == 0) return std::nullopt;
        return ReplicationPacket{{packet_.begin(), packet_.begin() + n}};
    }

    const ReplicationSchema schema_;
    std::recursive_mutex mutex_;
    std::unique_ptr<mrp_server, Destroy> server_;
    States states_{schema_};
    std::vector<uint8_t> packet_;
};

// What must happen to a client's copies, in order. A call that throws is reported; the next ones still come.
class ReplicationListener {
public:
    virtual ~ReplicationListener() = default;
    // Whether copies can be made now. While not, new entities wait, and are kept up to date meanwhile.
    virtual bool ready() = 0;
    // A new entity. integer and text follow for each field that is not at its default. False when no copy can be made just now:
    // it is offered again later, as it is then.
    virtual bool spawned(int32_t id, int32_t type, double x, double y, double z, float yaw, const std::string& data) = 0;
    virtual void despawned(int32_t id) = 0;
    // The next snapshot of its motion. absolute: it may be a jump, not a step.
    virtual void moved(int32_t id, double x, double y, double z, float yaw, bool absolute) = 0;
    virtual void integer(int32_t id, int32_t field, int64_t value) = 0;
    virtual void text(int32_t id, int32_t field, const std::string& value) = 0;
};

// A client's mirror of what a ReplicationServer tells it.
class ReplicationClient {
public:
    // warn hears of listeners that failed; without one they go to stderr.
    explicit ReplicationClient(const ReplicationSchema& schema, std::function<void(const std::string&)> warn = {})
        : warn_(std::move(warn)), client_(mrp_client_create(schema.native().get())), events_(MRP_MAX_RECORD) {
        if (!client_) throw Error(std::string("replication: ") + mrp_last_error());
        if (!warn_) warn_ = [](const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); };
    }

    ReplicationClient(const ReplicationClient&) = delete;
    ReplicationClient& operator=(const ReplicationClient&) = delete;

    // Takes a packet in and tells the listener what it changes. False when the packet was damaged: what could be read was used, and
    // the server should be asked to send everything again (ReplicationServer::resend_to).
    bool receive(const ReplicationPacket& packet, ReplicationListener& listener) {
        int32_t result = 0;
        {
            const std::lock_guard lock(mutex_);
            result = mrp_client_ingest(client_.get(), packet.data.data(), static_cast<int32_t>(packet.data.size()));
            if (result != MRP_ERR_DATA) detail::check_replication(result);
        }
        update(listener);
        return result != MRP_ERR_DATA;
    }

    // Offers the entities that waited for the listener to be ready.
    void update(ReplicationListener& listener) {
        bool refused = false;
        for (size_t bytes = 0; (bytes = list(!refused && listener.ready())) > 0;) {
            at_ = 0;
            while (at_ < bytes) refused |= !next(listener);
        }
    }

    // Forgets everything: the session ended. The listener is not told.
    void clear() {
        const std::lock_guard lock(mutex_);
        detail::check_replication(mrp_client_clear(client_.get()));
    }

    // Moves received so far for entities this client was never told of; many mean it lost track.
    int64_t unknown_moves() const {
        const std::lock_guard lock(mutex_);
        return mrp_client_unknown_moves(client_.get());
    }

private:
    struct Destroy {
        void operator()(mrp_client* c) const { mrp_client_destroy(c); }
    };

    size_t list(bool spawns) {
        const std::lock_guard lock(mutex_);
        return static_cast<size_t>(
            detail::check_replication(mrp_client_events(client_.get(), spawns ? 1 : 0, events_.data(), static_cast<int32_t>(events_.size()))));
    }

    // Hands on the next event; false when it was a spawn that was refused.
    bool next(ReplicationListener& listener) {
        const auto kind = get<int32_t>();
        const auto id = get<int32_t>();
        switch (kind) {
            case MRP_EVENT_SPAWN: return spawn(id, listener);
            case MRP_EVENT_DESPAWN: run(id, [&] { listener.despawned(id); }); break;
            case MRP_EVENT_MOVE:
            case MRP_EVENT_ABSOLUTE: {
                const auto x = get<double>();
                const auto y = get<double>();
                const auto z = get<double>();
                const auto yaw = get<float>();
                run(id, [&] { listener.moved(id, x, y, z, yaw, kind == MRP_EVENT_ABSOLUTE); });
                break;
            }
            case MRP_EVENT_FIELD: field(id, listener, true); break;
            default: throw Error("unknown replication event " + std::to_string(kind));
        }
        return true;
    }

    bool spawn(int32_t id, ReplicationListener& listener) {
        const auto type = get<int32_t>();
        const auto x = get<double>();
        const auto y = get<double>();
        const auto z = get<double>();
        const auto yaw = get<float>();
        const std::string data = text();
        bool accepted = true;  // one that throws would throw again: it is not offered twice
        run(id, [&] { accepted = listener.spawned(id, type, x, y, z, yaw, data); });
        for (auto fields = get<int32_t>(); fields > 0; fields--) field(id, listener, accepted);
        if (!accepted) {
            const std::lock_guard lock(mutex_);
            detail::check_replication(mrp_client_defer(client_.get(), id));
        }
        return accepted;
    }

    void field(int32_t id, ReplicationListener& listener, bool tell) {
        const auto field = get<int32_t>();
        if (get<int32_t>() == MRP_INT) {
            const auto value = get<int64_t>();
            if (tell) run(id, [&] { listener.integer(id, field, value); });
        } else {
            const std::string value = text();
            if (tell) run(id, [&] { listener.text(id, field, value); });
        }
    }

    template <class Call>
    void run(int32_t id, const Call& call) {
        try {
            call();
        } catch (const std::exception& e) {
            warn_("Applying an update to the copy of entity " + std::to_string(id) + " failed: " + e.what());
        }
    }

    template <class T>
    T get() {
        T value{};
        std::memcpy(&value, events_.data() + at_, sizeof value);
        at_ += sizeof value;
        return value;
    }

    std::string text() {
        const auto length = static_cast<size_t>(get<int32_t>());
        std::string out(events_.data() + at_, length);
        at_ += length;
        return out;
    }

    std::function<void(const std::string&)> warn_;
    mutable std::mutex mutex_;
    std::unique_ptr<mrp_client, Destroy> client_;
    std::vector<char> events_;
    size_t at_ = 0;  // where the next value in events_ is
};

}  // namespace mason::host
