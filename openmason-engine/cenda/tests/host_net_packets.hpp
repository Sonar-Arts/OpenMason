// What host_net_test and host_net_tcp_test share: a small protocol, and events written down as text.
#pragma once

#include "mason/host/net.hpp"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

inline int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using namespace mason::host;

struct Text {
    int32_t n = 0;
    std::string text;
};
struct Block {
    std::vector<uint8_t> raw;
};
struct Empty {};
struct Stranger {};  // in no registry

inline int encoded = 0;  // how often a Text was

inline void write_text(PacketBuffer& out, const Text& p) {
    encoded++;
    out.i32(p.n);
    out.string(p.text, 16);
}
inline Text read_text(PacketBuffer& in) {
    const int32_t n = in.read_i32();
    return {n, in.read_string(16)};
}
// A Text with bytes left over, which the other end cannot read.
inline void write_too_much(PacketBuffer& out, const Empty&) {
    write_text(out, {9, ""});
    for (int i = 0; i < 3; i++) out.u8(0);
}
inline void write_block(PacketBuffer& out, const Block& p) { out.blob(p.raw, 1 << 20); }
inline Block read_block(PacketBuffer& in) { return {in.read_blob(1 << 20)}; }
inline void write_empty(PacketBuffer&, const Empty&) {}
inline Empty read_empty(PacketBuffer&) { return {}; }

inline PacketRegistry protocol() {
    PacketRegistry r;
    for (const PacketDirection d : {PacketDirection::serverbound, PacketDirection::clientbound}) {
        r.add<Text>(d, 1, "Text", write_text, read_text);
        r.add<Empty>(d, 2, "Empty", write_empty, read_empty);
        r.add<Block>(d, 200, "Block", write_block, read_block);
    }
    return r;
}

// Its Empty is a Text nobody can read, its Text an Empty that is right.
inline PacketRegistry broken_protocol() {
    PacketRegistry r;
    for (const PacketDirection d : {PacketDirection::serverbound, PacketDirection::clientbound}) {
        r.add<Empty>(d, 1, "Broken", write_too_much, read_empty);
        r.add<Text>(d, 2, "Text", [](PacketBuffer&, const Text&) {}, read_text);
    }
    return r;
}

inline Packet text(int32_t n, std::string s = "") { return Packet::of(Text{n, std::move(s)}); }

// "connect", "7:hello", "block 100", "empty", "disconnect"
template <class Event>
std::string told(const Event& e) {
    using Kind = decltype(e.kind);
    if (e.kind == Kind::connect) return "connect";
    if (e.kind == Kind::disconnect) return "disconnect";
    if (const Text* t = e.packet.template as<Text>()) return std::to_string(t->n) + ":" + t->text;
    if (const Block* b = e.packet.template as<Block>()) return "block " + std::to_string(b->raw.size());
    return e.packet.template as<Empty>() != nullptr ? "empty" : "?";
}

using Log = std::vector<std::string>;

inline int finish(const char* test) {
    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("%s ok\n", test);
    return 0;
}
