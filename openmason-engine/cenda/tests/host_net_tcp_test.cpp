// The server and client a C++ game uses (mason/host/net.hpp) over TCP on this machine: contents, compression, broadcasts to
// clients that read different things, admission, kicks. Never on CI, like net_test. Plain CHECKs.

#include "host_net_packets.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <thread>

namespace {

const PacketRegistry packets = protocol();

template <class Condition>
bool until(const Condition& condition) {
    for (int i = 0; i < 5000; i++) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

struct Server {
    Log warnings, heard;
    std::vector<NetworkServer::Event> events;
    NetworkServer net;

    explicit Server(const ServerLimits& limits = {}, int32_t admission = 1)
        : net(packets, limits, admission, [this](const std::string& w) { warnings.push_back(w); }) {
        net.start(NetAddress::local("host-net-tcp-test"), NetAddress::tcp("127.0.0.1", 0));
    }
    NetAddress address() const { return NetAddress::tcp("localhost", net.tcp_port()); }
    bool hears(size_t count) {
        return until([&] {
            net.drain([&](const NetworkServer::Event& e) { events.push_back(e), heard.push_back(told(e)); });
            return events.size() >= count;
        });
    }
};

struct Client {
    Log heard;
    std::vector<NetworkClient::Event> events;
    NetworkClient net;
    std::shared_ptr<ClientConnection> up;

    explicit Client(const NetAddress& to, const PacketRegistry& protocol = packets) : net(protocol, [](const std::string&) {}), up(net.connect(to)) {}
    explicit Client(const Server& server, const PacketRegistry& protocol = packets) : Client(server.address(), protocol) {}
    bool hears(size_t count) {
        return until([&] {
            net.drain([&](const NetworkClient::Event& e) { events.push_back(e), heard.push_back(told(e)); });
            return events.size() >= count;
        });
    }
};

void test_packets() {
    Server server;
    CHECK(server.net.tcp_port() > 0);
    Client client(server);
    const int64_t before = detail::net_nanos();
    CHECK(client.up->send(text(-7, "h\xC3\xA9llo \xE2\x82\xAC")) && server.hears(2));
    CHECK((server.heard == Log{"connect", "-7:h\xC3\xA9llo \xE2\x82\xAC"}));
    CHECK(server.events[1].received_nanos >= before - 1'000'000 && server.events[1].received_nanos <= detail::net_nanos());

    const auto down = server.events[0].connection;
    CHECK(!down->local() && down->writable());
    down->set_peer_methods(mnt_blob_methods());
    Block block{std::vector<uint8_t>(100'000, 0)};
    for (size_t i = 500; i < 900; i++) block.raw[i] = 3;
    server.net.begin_batch();
    down->send(Packet::of(block));
    server.net.connections().broadcast(text(1, "all"));
    server.net.connections().broadcast_except(down.get(), text(2, "none"));
    server.net.end_batch();
    down->send_and_close(text(3, "last"));
    CHECK(client.hears(5));
    CHECK((client.heard == Log{"connect", "block 100000", "1:all", "3:last", "disconnect"}));
    CHECK(client.events[1].packet.as<Block>()->raw == block.raw && !client.up->active());
    const NetStats stats = server.net.stats();
    CHECK(stats.packets_in == 1 && stats.packets_out == 3 && stats.bytes_out < 1000);
}

// One encoding for all that read the same, each with what it can read; one client is in this process.
void test_broadcast_by_methods() {
    Server server;
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 4; i++) {
        clients.push_back(std::make_unique<Client>(server));
        clients.back()->up->send(text(i));
    }
    CHECK(server.hears(8));
    clients.push_back(std::make_unique<Client>(NetAddress::local("host-net-tcp-test")));
    CHECK(server.hears(9));
    const auto all = server.net.connections().all();
    for (const size_t i : {size_t{0}, size_t{2}}) all[i]->set_peer_methods(mnt_blob_methods());
    encoded = 0;
    server.net.connections().broadcast(text(7));
    CHECK(encoded == 3);
    Block block{std::vector<uint8_t>(50'000, 5)};
    server.net.connections().broadcast(Packet::of(block));
    for (const auto& c : clients) {
        CHECK(c->hears(3) && (c->heard == Log{"connect", "7:", "block 50000"}) && c->events[2].packet.as<Block>()->raw == block.raw);
    }
    // Two as they are, two compressed. What was written counts a moment after it arrives.
    CHECK(until([&] { return server.net.stats().packets_out == 8; }));
    const int64_t sent = server.net.stats().bytes_out;
    CHECK(sent > 100'000 && sent < 105'000);
}

void test_malformed() {
    Server server({}, -1);
    const PacketRegistry strange = broken_protocol();
    Client client(server, strange);
    client.up->send(text(1));
    client.up->send(Packet::of(Empty{}));
    client.up->send(text(1));
    CHECK(server.hears(3) && (server.heard == Log{"connect", "empty", "disconnect"}));
    CHECK(server.events[2].reason.find("3 unread byte(s) after packet Text") != std::string::npos);
    CHECK(client.hears(2) && client.heard.back() == "disconnect");
}

void test_limits() {
    {
        ServerLimits limits;
        limits.admission_timeout_millis = 100;
        Server server(limits);
        Client client(server);
        client.up->send(Packet::of(Empty{}));  // not the one that admits it
        CHECK(server.hears(2) && (server.heard == Log{"connect", "disconnect"}));
    }
    const std::pair<Packet, std::string> kicks[] = {{text(99, "too fast"), "99:too fast"}, {Packet::of(Empty{}), "empty"}};
    for (const auto& [kick, seen] : kicks) {
        ServerLimits limits;
        limits.packets_per_second = 1;
        limits.packet_burst = 5;
        Server server(limits);
        server.net.set_kick_packet(kick);
        Client client(server);
        for (int i = 0; i < 6; i++) client.up->send(text(i));  // one too many; more could reset the connection before it has read why
        CHECK(client.hears(3) && (client.heard == Log{"connect", seen, "disconnect"}));
    }
}

void test_failures() {
    int32_t port = 0;
    {
        Server server;
        port = server.net.tcp_port();
        NetworkServer second(packets);
        std::string why;
        try {
            second.start(std::nullopt, NetAddress::tcp("127.0.0.1", port));
        } catch (const NetError& e) {
            why = e.what();
        }
        CHECK(!why.empty());
    }
    NetworkClient client(packets);
    std::string why;
    try {
        client.connect(NetAddress::tcp("127.0.0.1", port));
    } catch (const NetError& e) {
        why = e.what();
    }
    CHECK(why.find("127.0.0.1") != std::string::npos);
}

}  // namespace

int main() {
    test_packets();
    test_broadcast_by_methods();
    test_malformed();
    test_limits();
    test_failures();
    return finish("host_net_tcp");
}
