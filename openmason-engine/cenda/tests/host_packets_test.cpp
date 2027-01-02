// Packets of a C++ game (mason/host/utf8.hpp, packet_buffer.hpp, packets.hpp): the bytes Java's PacketBuffer writes, what both refuse, and text
// that Java repaired. Plain CHECKs.
//   host_packets [<a file of more repaired texts>]

#include "mason/host/packets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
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

using mason::host::Error;
using mason::host::Packet;
using mason::host::PacketBuffer;
using mason::host::PacketDirection;
using mason::host::PacketError;
using mason::host::PacketRegistry;
using Bytes = std::vector<uint8_t>;

template <class Call>
std::string refused(const Call& call) {
    try {
        call();
    } catch (const PacketError& e) {
        return e.what();
    }
    return "";
}

// An Error that is no PacketError: the program did something wrong, not the peer.
template <class Call>
bool misused(const Call& call) {
    try {
        call();
    } catch (const PacketError&) {
        return false;
    } catch (const Error&) {
        return true;
    }
    return false;
}

Bytes bytes_of(const PacketBuffer& b) { return {b.data().begin(), b.data().end()}; }

PacketBuffer view(const Bytes& bytes) { return PacketBuffer(std::span<const uint8_t>(bytes)); }

std::string unhex(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16));
    return out;
}

void numbers() {
    PacketBuffer b;
    b.u8(0xAB);
    b.boolean(true);
    b.i16(-2);
    b.i32(0x01020304);
    b.i64(-3);
    b.f32(1.5F);
    b.f64(-2.0);
    CHECK(bytes_of(b) == (Bytes{0xAB, 1, 0xFF, 0xFE, 1, 2, 3, 4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFD, 0x3F, 0xC0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0}));
    CHECK(b.read_u8() == 0xAB && b.read_boolean() && b.read_i16() == -2 && b.read_i32() == 0x01020304 && b.read_i64() == -3 && b.read_f32() == 1.5F);
    CHECK(b.remaining() == 8 && b.read_f64() == -2.0 && b.remaining() == 0);
    CHECK(refused([&] { b.read_u8(); }) == "Truncated packet: need 1, have 0");
    const Bytes three{1, 2, 3};
    PacketBuffer in = view(three);
    CHECK(refused([&] { in.read_i32(); }) == "Truncated packet: need 4, have 3");
    CHECK(in.remaining() == 3);  // it took nothing
    CHECK(misused([&] { in.u8(1); }));

    // What is no number keeps its bits.
    PacketBuffer nan;
    nan.i32(0x7FC12345);
    nan.f32(nan.read_f32());
    CHECK(nan.read_i32() == 0x7FC12345);
}

void varints() {
    const auto written = [](int32_t v) {
        PacketBuffer b;
        b.varint(v);
        return bytes_of(b);
    };
    CHECK(written(0) == Bytes{0} && written(127) == Bytes{127} && written(128) == (Bytes{0x80, 1}) && written(300) == (Bytes{0xAC, 2}));
    CHECK(written(-1) == (Bytes{0xFF, 0xFF, 0xFF, 0xFF, 0x0F}));
    for (const int32_t v : {0, 1, 127, 128, 16383, 16384, -1, std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min()}) {
        const Bytes b = written(v);
        PacketBuffer in = view(b);
        CHECK(in.read_varint() == v && in.remaining() == 0);
    }
    const Bytes wide{0xFF, 0xFF, 0xFF, 0xFF, 0x7F}, long_zero{0x80, 0x80, 0}, endless{0x80, 0x80, 0x80, 0x80, 0x80, 1}, cut{0x80};
    CHECK(view(wide).read_varint() == -1);  // bits over 32 are dropped
    CHECK(view(long_zero).read_varint() == 0);
    CHECK(refused([&] { view(endless).read_varint(); }) == "VarInt too large");
    CHECK(refused([&] { view(cut).read_varint(); }) == "Truncated packet: need 1, have 0");
}

void texts() {
    const std::string smile = "\xF0\x9F\x98\x80";  // two units, four bytes
    PacketBuffer b;
    b.string("a\xC3\xA9" + smile, 4);
    CHECK(bytes_of(b) == (Bytes{7, 'a', 0xC3, 0xA9, 0xF0, 0x9F, 0x98, 0x80}));
    CHECK(b.read_string(4) == "a\xC3\xA9" + smile);
    CHECK(refused([&] { b.string(smile, 1); }) == "String exceeds 1 chars (got 2)");
    CHECK(b.remaining() == 0);  // nothing was written

    b.string("abcde", 5);
    CHECK(refused([&] { b.read_string(1); }) == "String byte length out of range: 5");  // five bytes are no single unit
    PacketBuffer c;
    c.string("abcd", 4);
    CHECK(refused([&] { c.read_string(1); }) == "String exceeds 1 chars (got 4)");  // four may be
    PacketBuffer negative;
    negative.varint(-1);
    CHECK(refused([&] { negative.read_string(9); }) == "String byte length out of range: -1");
    PacketBuffer lie;
    lie.varint(1000);
    CHECK(refused([&] { lie.read_string(1000); }) == "Truncated packet: need 1000, have 0");
    // A broken byte counts once it is repaired.
    const Bytes broken{3, 0xFF, 0xFF, 'a'};
    CHECK(view(broken).read_string(3) == "\xEF\xBF\xBD\xEF\xBF\xBD" "a");

    PacketBuffer d;
    d.bytes(Bytes{1, 2}, 2);
    CHECK(bytes_of(d) == (Bytes{2, 1, 2}));
    CHECK(refused([&] { d.bytes(Bytes(3), 2); }) == "Byte array exceeds 2 (got 3)");
    PacketBuffer same;
    same.bytes(Bytes{1, 2}, 2);
    CHECK(refused([&] { d.read_bytes(1); }) == "Byte array length out of range: 2");
    CHECK(same.read_bytes(2) == (Bytes{1, 2}));
    PacketBuffer r;
    r.raw(Bytes{5, 6, 7});
    CHECK(r.read_raw(2)[1] == 6 && r.remaining() == 1);
}

// Each line: bytes, what Java made of them, in UTF-8 and in UTF-16.
void repaired(const std::string& file) {
    std::ifstream in(file);
    std::string broken, utf8, units;
    int count = 0;
    while (in >> broken >> utf8 >> units) {
        const std::string bytes = unhex(broken), right = unhex(utf8);
        std::u16string java;
        for (size_t i = 0; i < units.size(); i += 4) java += static_cast<char16_t>(std::stoi(units.substr(i, 4), nullptr, 16));
        const bool good = mason::host::repaired_utf8(bytes) == right && mason::host::to_utf16(bytes) == java && mason::host::from_utf16(java) == right
                          && mason::host::utf16_units(right) == static_cast<int32_t>(java.size());
        CHECK(good);
        if (!good) std::fprintf(stderr, "  of %s\n", broken.c_str());
        count++;
    }
    CHECK(count >= 200);
    std::printf("%d texts\n", count);
}

void units() {
    using namespace mason::host;
    CHECK(from_utf16(std::u16string{u'a', static_cast<char16_t>(0xD83D)}) == "a?");
    CHECK(from_utf16(std::u16string{static_cast<char16_t>(0xDE00), u'a'}) == "?a");
    CHECK(from_utf16(std::u16string{static_cast<char16_t>(0xD83D), static_cast<char16_t>(0xD83D), static_cast<char16_t>(0xDE00)}) == "?\xF0\x9F\x98\x80");
    CHECK(first_units("abc", 3) == "abc" && first_units("abc", 2) == "ab" && first_units("\xC3\xA9\xC3\xA9", 1) == "\xC3\xA9");
    CHECK(first_units("a\xF0\x9F\x98\x80", 2) == "a?" && first_units("a\xF0\x9F\x98\x80", 3) == "a\xF0\x9F\x98\x80");
}

void blobs() {
    Bytes raw(4000);
    for (size_t i = 0; i < raw.size(); i++) raw[i] = static_cast<uint8_t>(i / 100);
    const int32_t all = mnt_blob_methods();

    PacketBuffer plain;
    plain.i32(7);
    plain.blob(raw, 4000);
    CHECK(plain.remaining() == 4 + 1 + 2 + 4000 && plain.raw_blob_at() == -1);  // whoever reads it said nothing of compression
    CHECK(misused([&] { plain.u8(1); }) && misused([&] { plain.raw(raw); }));
    PacketBuffer small;
    small.set_peer_methods(all);
    small.i32(7);
    small.blob(raw, 4000);
    CHECK(small.remaining() < 300);
    for (PacketBuffer* b : {&plain, &small}) {
        CHECK(b->read_i32() == 7 && b->read_blob(4000) == raw && b->remaining() == 0);
    }

    // For mnt_send_blob: the head, and where the raw bytes start.
    PacketBuffer apart;
    apart.keep_blob_raw().set_peer_methods(all);
    apart.i32(7);
    apart.blob(raw, 4000);
    CHECK(apart.raw_blob_at() == 4 && apart.peer_methods() == all && apart.remaining() == 4004);
    CHECK(std::ranges::equal(apart.data().subspan(4), raw) && misused([&] { apart.u8(1); }));
    apart.clear();
    CHECK(apart.raw_blob_at() == -1 && apart.peer_methods() == 0 && apart.remaining() == 0);
    apart.blob({}, 0);
    CHECK(apart.remaining() == 2 && apart.read_blob(0).empty());

    PacketBuffer b;
    CHECK(refused([&] { b.blob(raw, 3999); }) == "Blob exceeds 3999 (got 4000)");
    b.blob(raw, 4000);
    CHECK(refused([&] { b.read_blob(3999); }) == "Not a blob of up to 3999 bytes");
    const Bytes nonsense{1, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 3, 1, 2, 3}, broken{1, 100, 3, 1, 2, 3};
    CHECK(refused([&] { view(nonsense).read_blob(1 << 20); }) == "Not a blob of up to 1048576 bytes");
    CHECK(refused([&] { view(broken).read_blob(1 << 20); }) == "Corrupt blob");
}

struct Chat {
    std::string text;
};
struct Move {
    int32_t x = 0;
};
struct Unknown {};

void write_chat(PacketBuffer& out, const Chat& p) { out.string(p.text, 8); }
Chat read_chat(PacketBuffer& in) { return {in.read_string(8)}; }
void write_move(PacketBuffer& out, const Move& p) { out.i32(p.x); }
Move read_move(PacketBuffer& in) { return {in.read_i32()}; }

void registry() {
    using enum PacketDirection;
    PacketRegistry r;
    r.add<Chat>(serverbound, 200, "Chat", write_chat, read_chat);
    r.add<Chat>(clientbound, 3, "Chat", write_chat, read_chat);  // each direction has numbers of its own
    r.add<Move>(serverbound, 2, "Move", write_move, read_move);
    CHECK(misused([&] { r.add<Unknown>(serverbound, 2, "Unknown", [](PacketBuffer&, const Unknown&) {}, [](PacketBuffer&) { return Unknown{}; }); }));
    CHECK(misused([&] { r.add<Move>(serverbound, 9, "Move", write_move, read_move); }));
    CHECK(r.all(serverbound).size() == 2 && r.all(serverbound)[1].first == 200 && r.id_of<Chat>(clientbound) == 3);

    const Packet chat = Packet::of(Chat{"hi"});
    const Packet copy = chat;
    CHECK(copy.as<Chat>() == chat.as<Chat>() && chat.as<Chat>()->text == "hi" && chat.as<Move>() == nullptr);
    CHECK(!Packet() && chat && Packet().as<Chat>() == nullptr);

    PacketBuffer b;
    r.encode(serverbound, chat, b);
    CHECK(bytes_of(b) == (Bytes{0xC8, 1, 2, 'h', 'i'}));
    const Packet back = r.decode(serverbound, b);
    CHECK(back.as<Chat>() != nullptr && back.as<Chat>()->text == "hi" && std::string(r.name(serverbound, back)) == "Chat" && r.id(serverbound, back) == 200);

    PacketBuffer body;
    CHECK(r.encode_body(serverbound, Packet::of(Move{-5}), body) == 2 && body.remaining() == 4);
    CHECK(r.decode_body(serverbound, 2, body).as<Move>()->x == -5);

    CHECK(misused([&] { r.encode(clientbound, Packet::of(Move{}), b); }));
    CHECK(misused([&] { r.encode(clientbound, Packet(), b); }));
    const Bytes none{9}, more{2, 0, 0, 0, 1, 77, 78}, less{2, 0, 0};
    PacketBuffer a = view(none), m = view(more), l = view(less);
    CHECK(refused([&] { r.decode(serverbound, a); }) == "Unknown packet id 9 for SERVERBOUND");
    CHECK(refused([&] { r.decode(serverbound, m); }) == "2 unread byte(s) after packet Move (id 2)");
    CHECK(refused([&] { r.decode(serverbound, l); }) == "Truncated packet: need 4, have 2");
}

}  // namespace

int main(int argc, char** argv) {
    numbers();
    varints();
    texts();
    units();
    repaired(MASON_HOST_FIXTURES "/java_utf8.txt");
    if (argc > 1) repaired(argv[1]);
    blobs();
    registry();
    if (failures == 0) std::puts("host_packets: ok");
    return failures == 0 ? 0 : 1;
}
