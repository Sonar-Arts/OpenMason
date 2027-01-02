// The packets of a protocol: number, name and codec of each type, for each direction. The C++ side of com.openmason.engine.net.PacketRegistry.
//
//     struct Chat { std::string text; };
//     void encode(PacketBuffer& out, const Chat& p) { out.string(p.text, 256); }
//     Chat decode_chat(PacketBuffer& in) { return {in.read_string(256)}; }
//
//     PacketRegistry protocol;
//     protocol.add<Chat>(PacketDirection::serverbound, 0, "ChatC2S", encode, decode_chat);
//     Packet packet = Packet::of(Chat{"hello"});
//     if (const Chat* chat = packet.as<Chat>()) ...
#pragma once

#include "mason/host/packet_buffer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

namespace mason::host {

enum class PacketDirection { clientbound, serverbound };

// Any packet: cheap to copy, never changes, may go to another thread.
class Packet {
public:
    // No packet: as() finds nothing in it.
    Packet() = default;

    template <class T>
    static Packet of(T value) {
        Packet packet;
        packet.value_ = std::make_shared<const T>(std::move(value));
        packet.type_ = typeid(T);
        return packet;
    }

    // nullptr when it is another one.
    template <class T>
    const T* as() const {
        return type_ == typeid(T) ? static_cast<const T*>(value_.get()) : nullptr;
    }

    std::type_index type() const { return type_; }
    explicit operator bool() const { return value_ != nullptr; }

private:
    std::shared_ptr<const void> value_;
    std::type_index type_ = typeid(void);
};

// Filled once at the start, only read after that: then any thread may use it.
class PacketRegistry {
public:
    struct Entry {
        int32_t id;
        const char* name;
        std::type_index type;
        std::function<void(PacketBuffer&, const Packet&)> encode;
        std::function<Packet(PacketBuffer&)> decode;
    };

    // `name` has to outlive the registry. Throws when the number or the type is taken in that direction.
    template <class T>
    void add(PacketDirection direction, int32_t id, const char* name, void (*write)(PacketBuffer&, const T&), T (*read)(PacketBuffer&)) {
        Side& side = sides_[static_cast<size_t>(direction)];
        if (side.by_id.contains(id)) throw Error("Duplicate packet id " + std::to_string(id) + " for " + text(direction));
        if (side.by_type.contains(typeid(T))) throw Error(std::string("Duplicate packet type ") + name + " for " + text(direction));
        side.by_id.emplace(id, Entry{id, name, typeid(T), [write](PacketBuffer& out, const Packet& packet) { write(out, *packet.as<T>()); },
                                     [read](PacketBuffer& in) { return Packet::of<T>(read(in)); }});
        side.by_type.emplace(typeid(T), id);
    }

    // The packet's number (varint) and its body.
    void encode(PacketDirection direction, const Packet& packet, PacketBuffer& out) const {
        const Entry& e = entry(direction, packet.type());
        out.varint(e.id);
        e.encode(out, packet);
    }

    // Reads what encode wrote, which has to be all of `in`.
    Packet decode(PacketDirection direction, PacketBuffer& in) const {
        const int32_t id = in.read_varint();
        return decode_body(direction, id, in);
    }

    // The same without the number, which mnt_send and mnt_event carry beside the body. encode_body returns it.
    int32_t encode_body(PacketDirection direction, const Packet& packet, PacketBuffer& out) const {
        const Entry& e = entry(direction, packet.type());
        e.encode(out, packet);
        return e.id;
    }

    Packet decode_body(PacketDirection direction, int32_t id, PacketBuffer& in) const {
        const Side& side = sides_[static_cast<size_t>(direction)];
        const auto found = side.by_id.find(id);
        if (found == side.by_id.end()) throw PacketError("Unknown packet id " + std::to_string(id) + " for " + text(direction));
        Packet packet = found->second.decode(in);
        if (in.remaining() > 0) {
            throw PacketError(std::to_string(in.remaining()) + " unread byte(s) after packet " + found->second.name + " (id " + std::to_string(id) + ")");
        }
        return packet;
    }

    const char* name(PacketDirection direction, const Packet& packet) const { return entry(direction, packet.type()).name; }
    int32_t id(PacketDirection direction, const Packet& packet) const { return entry(direction, packet.type()).id; }

    template <class T>
    int32_t id_of(PacketDirection direction) const {
        return entry(direction, typeid(T)).id;
    }

    // Number and name of every packet of a direction, by number.
    std::vector<std::pair<int32_t, const char*>> all(PacketDirection direction) const {
        std::vector<std::pair<int32_t, const char*>> out;
        for (const auto& [id, e] : sides_[static_cast<size_t>(direction)].by_id) out.emplace_back(id, e.name);
        return out;
    }

private:
    struct Side {
        std::map<int32_t, Entry> by_id;
        std::map<std::type_index, int32_t> by_type;
    };

    static const char* text(PacketDirection direction) { return direction == PacketDirection::clientbound ? "CLIENTBOUND" : "SERVERBOUND"; }

    const Entry& entry(PacketDirection direction, std::type_index type) const {
        const Side& side = sides_[static_cast<size_t>(direction)];
        const auto found = side.by_type.find(type);
        if (found == side.by_type.end()) throw Error(std::string("Unregistered packet ") + type.name() + " for " + text(direction));
        return side.by_id.at(found->second);
    }

    std::array<Side, 2> sides_;
};

}  // namespace mason::host
