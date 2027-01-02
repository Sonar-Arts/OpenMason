// The server and client a C++ game uses (mason/host/net.hpp), over connections inside this process: packets, events, batches,
// broadcasts, and what happens when something goes wrong. Sockets are host_net_tcp_test's, the rules net_test's. Plain CHECKs.

#include "host_net_packets.hpp"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

template <class Call>
std::string refused(const Call& call) {
    try {
        call();
    } catch (const Error& e) {
        return e.what();
    }
    return "";
}

const PacketRegistry packets = protocol();
const NetAddress here = NetAddress::local("host-net-test");

// A server with one client, and what both heard.
struct Pair {
    Log server_warnings, client_warnings, at_server, at_client;
    NetworkServer server{packets, {}, -1, [this](const std::string& w) { server_warnings.push_back(w); }};
    NetworkClient client{packets, [this](const std::string& w) { client_warnings.push_back(w); }};
    std::shared_ptr<ClientConnection> up;
    std::shared_ptr<ServerConnection> down;
    std::string why;

    Pair() {
        server.start(here, std::nullopt);
        up = client.connect(here);
        server.drain([&](const NetworkServer::Event& e) { down = e.connection; });
        client.drain([](const NetworkClient::Event&) {});
    }
    void serve() {
        server.drain([&](const NetworkServer::Event& e) { at_server.push_back(told(e)), why = e.reason; });
    }
    void frame(int64_t budget = std::numeric_limits<int64_t>::max()) {
        client.drain([&](const NetworkClient::Event& e) { at_client.push_back(told(e)), why = e.reason; }, budget);
    }
};

void test_packets() {
    Pair p;
    CHECK(p.down && p.down->local() && p.down->active() && p.down->writable() && p.up->active());
    CHECK(p.up->send(text(-7, "h\xC3\xA9llo \xE2\x82\xAC")) && p.up->send(Packet::of(Empty{})));
    p.serve();
    CHECK((p.at_server == Log{"-7:h\xC3\xA9llo \xE2\x82\xAC", "empty"}));

    // A blob arrives whole, whatever the client can decompress; it was not compressed.
    Block block{std::vector<uint8_t>(100'000, 3)};
    block.raw[777] = 9;
    p.down->set_peer_methods(mnt_blob_methods());
    CHECK(p.down->peer_methods() == mnt_blob_methods() && p.down->send(Packet::of(block)));
    bool same = false;
    p.client.drain([&](const NetworkClient::Event& e) { same = e.packet.as<Block>() != nullptr && e.packet.as<Block>()->raw == block.raw; });
    CHECK(same);
    CHECK(p.server.stats().packets_out == 0 && p.server.tcp_port() == -1);  // TCP only

    p.down->send_and_close(text(3, "last"));
    p.frame();
    CHECK((p.at_client == Log{"3:last", "disconnect"}) && !p.up->active());
    p.serve();
    CHECK(p.at_server.back() == "disconnect" && p.server.connections().size() == 0);
    CHECK(!p.down->send(text(1)) && !p.up->send(text(1)) && !p.down->writable());
}

void test_attachments() {
    struct Player {
        int id;
    };
    Pair p;
    CHECK(p.down->attachment<Player>() == nullptr);
    p.down->set_attachment(std::make_shared<Player>(Player{5}));
    CHECK(p.down->attachment<Player>()->id == 5 && !refused([&] { p.down->attachment<int>(); }).empty());
    p.up->close();
    int left = 0;
    p.server.drain([&](const NetworkServer::Event& e) { left = e.connection->attachment<Player>()->id, p.why = e.reason; });
    CHECK(left == 5 && p.why == "Closed by the other end");
    p.down->set_attachment(nullptr);
    CHECK(p.down->attachment<Player>() == nullptr);

    // One that looks at its connection as it goes: it is not taken off in the middle of a lock.
    struct Leaving {
        ServerConnection* of;
        bool* alone;
        ~Leaving() {
            if (of != nullptr) *alone = of->attachment<Leaving>() == nullptr;
        }
    };
    bool alone = false;
    p.down->set_attachment(std::make_shared<Leaving>(p.down.get(), &alone));
    p.down->set_attachment(nullptr);
    CHECK(alone);
}

void test_failing_receivers_and_budgets() {
    Pair p;
    for (int i = 0; i < 5; i++) p.down->send(text(i));
    p.frame(0);
    CHECK((p.at_client == Log{"0:"}));
    p.client.drain([](const NetworkClient::Event&) { throw std::runtime_error("expected"); }, 0);
    p.client.drain([](const NetworkClient::Event&) { throw 1; }, 0);
    p.frame();
    CHECK((p.at_client == Log{"0:", "3:", "4:"}) && p.client_warnings.size() == 2 && p.client_warnings[0].ends_with(": expected"));

    // A server takes what was there when it began, and no more than it was told to.
    for (int i = 0; i < 3; i++) p.up->send(text(i));
    p.server.drain([&](const NetworkServer::Event&) { p.up->send(text(9)); }, 2);
    CHECK(p.at_server.empty());
    p.server.drain([&](const NetworkServer::Event& e) {
        p.at_server.push_back(told(e));
        p.up->send(text(8));
    });
    CHECK((p.at_server == Log{"2:", "9:", "9:"}));
    p.serve();
    CHECK((p.at_server == Log{"2:", "9:", "9:", "8:", "8:", "8:"}));

    // More than one native batch.
    p.at_server.clear();
    for (int i = 0; i < 600; i++) p.up->send(text(i));
    p.serve();
    CHECK(p.at_server.size() == 600 && p.at_server.back() == "599:");
    // A drain inside a receiver: everybody gets theirs.
    for (int i = 0; i < 3; i++) p.up->send(text(i));
    p.at_server.clear();
    p.server.drain([&](const NetworkServer::Event& e) {
        p.at_server.push_back("outer " + told(e));
        if (e.packet.as<Text>()->n == 0) p.server.drain([&](const NetworkServer::Event& i) { p.at_server.push_back("inner " + told(i)); }, 1);
    });
    CHECK((p.at_server == Log{"outer 0:", "inner 1:", "outer 2:"}));
}

void test_closing() {
    {
        Pair p;
        for (int i = 0; i < 3; i++) p.up->send(text(i));
        p.server.drain([&](const NetworkServer::Event& e) {
            p.at_server.push_back(told(e));
            p.server.shutdown();
        });
        CHECK((p.at_server == Log{"0:", "1:", "2:"}));  // what it had been given already
        p.serve();
        CHECK(p.at_server.size() == 3 && !p.up->active() && !p.down->active());
        p.frame();
        CHECK((p.at_client == Log{"disconnect"}));
    }
    {
        Pair p;
        for (int i = 0; i < 3; i++) p.down->send(text(i));
        p.frame(0);
        std::thread([&] { p.client.shutdown(); }).join();  // with the rest of a batch
        p.frame();
        CHECK((p.at_client == Log{"0:"}));
        p.serve();
        CHECK((p.at_server == Log{"disconnect"}));
    }
    {
        Pair p;
        p.up->send(text(0));
        p.up->send(text(1));
        p.server.drain([&](const NetworkServer::Event& e) {  // closing one connection: what it sent before still counts
            p.at_server.push_back(told(e));
            e.connection->close();
        });
        p.serve();
        CHECK((p.at_server == Log{"0:", "1:", "disconnect"}) && p.why == "Closed by the server");
    }
    // A connection may outlive its server.
    std::shared_ptr<ServerConnection> left;
    {
        Pair p;
        left = p.down;
    }
    CHECK(!left->active() && !left->send(text(1)));
    left->close();
}

void test_malformed() {
    const PacketRegistry strange = broken_protocol();
    {
        Log warnings, heard;
        NetworkServer server(packets, {}, -1, [&](const std::string& w) { warnings.push_back(w); });
        server.start(here, std::nullopt);
        NetworkClient client(strange);
        const auto up = client.connect(here);
        std::string why;
        up->send(text(1));                 // arrives as an Empty
        up->send(Packet::of(Empty{}));     // three bytes too many
        up->send(text(1));                 // right again, but nobody listens any more
        server.drain([&](const NetworkServer::Event& e) { heard.push_back(told(e)); });
        CHECK((heard == Log{"connect", "empty"}) && !up->active());
        server.drain([&](const NetworkServer::Event& e) { heard.push_back(told(e)), why = e.reason; });
        CHECK((heard == Log{"connect", "empty", "disconnect"}));
        CHECK(why == "Malformed packet: 3 unread byte(s) after packet Text (id 1)");
        CHECK(warnings.size() == 1 && warnings[0].find("malformed packet (3 unread") != std::string::npos);
    }
    {
        Log heard;
        NetworkServer server(strange);
        server.start(here, std::nullopt);
        NetworkClient client(packets, [](const std::string&) {});
        client.connect(here);
        server.drain([&](const NetworkServer::Event& e) {
            e.connection->send(text(1));
            e.connection->send(Packet::of(Empty{}));
            e.connection->send(text(1));
        });
        for (int i = 0; i < 2; i++) client.drain([&](const NetworkClient::Event& e) { heard.push_back(told(e)); });
        CHECK((heard == Log{"connect", "empty", "disconnect"}));
    }
}

void test_broadcasts() {
    NetworkServer server(packets);
    server.start(here, std::nullopt);
    std::vector<std::unique_ptr<NetworkClient>> clients;
    for (int i = 0; i < 4; i++) {
        clients.push_back(std::make_unique<NetworkClient>(packets));
        clients.back()->connect(here);
    }
    server.drain([&](const NetworkServer::Event& e) { e.connection->set_attachment(std::make_shared<int>(static_cast<int>(server.connections().size()))); });
    const auto all = server.connections().all();
    CHECK(all.size() == 4);
    for (size_t i = 0; i < all.size(); i++) {
        CHECK(*all[i]->attachment<int>() == static_cast<int>(i) + 1 && server.connections().find(all[i]->id()) == all[i]);
        CHECK(i == 0 || all[i - 1]->id() < all[i]->id());
    }

    encoded = 0;
    server.connections().broadcast(text(1));
    CHECK(encoded == 1);
    server.connections().broadcast_except(all[1].get(), text(2), true);
    server.connections().set_broadcast_filter([&](const ServerConnection& c) { return &c != all[3].get(); });
    server.connections().broadcast(text(3));
    const Log expected[] = {{"connect", "1:", "2:", "3:"}, {"connect", "1:", "3:"}, {"connect", "1:", "2:", "3:"}, {"connect", "1:", "2:"}};
    for (size_t i = 0; i < clients.size(); i++) {
        Log heard;
        clients[i]->drain([&](const NetworkClient::Event& e) { heard.push_back(told(e)); });
        CHECK(heard == expected[i]);
    }
}

void test_batches() {
    Pair p;
    p.server.begin_batch();
    p.down->send(text(1));
    std::thread([&] { p.up->send(text(5)), p.down->send(text(2)); }).join();
    p.frame();
    // Packets of a connection keep their order, so the other thread's takes along what waited before it.
    CHECK((p.at_client == Log{"1:", "2:"}));
    p.down->send(text(3));
    p.frame();
    CHECK(p.at_client.size() == 2);
    p.server.flush_batch();
    p.down->send(text(4));
    p.frame();
    CHECK((p.at_client == Log{"1:", "2:", "3:"}));
    p.server.end_batch();
    p.down->send(text(5));
    p.frame();
    CHECK((p.at_client == Log{"1:", "2:", "3:", "4:", "5:"}));
}

void test_arrival_times() {
    Pair p;
    const auto now = [] { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const int64_t before = now();
    p.up->send(text(1));
    const int64_t sent = now();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    int64_t received = 0;
    p.server.drain([&](const NetworkServer::Event& e) { received = e.received_nanos; });
    // Between the two, but for the moment between two readings of the clock: not when it was drained.
    CHECK(received >= before - 1'000'000 && received < sent + 15'000'000);
}

void test_what_cannot_be_sent() {
    Pair p;
    CHECK(!p.down->send(text(1, "longer than sixteen characters")) && p.server_warnings.size() == 1);
    CHECK(p.server_warnings[0] == "Not sent, cannot be encoded: Text: String exceeds 16 chars (got 30)");
    CHECK(!p.down->send(Packet::of(Stranger{})) && p.server_warnings.size() == 2);
    p.down->send_and_close(Packet::of(Stranger{}));
    CHECK(p.down->active() && p.down->send(text(2, "sixteen letters!")));
    p.frame();
    CHECK((p.at_client == Log{"2:sixteen letters!"}));
}

void test_failures() {
    NetworkClient client(packets);
    CHECK(refused([&] { client.connect(NetAddress::local("nobody")); }).find("nobody") != std::string::npos);
    CHECK(client.connection() == nullptr);
    NetworkServer server(packets), second(packets);
    server.start(here, std::nullopt);
    CHECK(!refused([&] { second.start(here, std::nullopt); }).empty());
    ServerLimits wrong;
    wrong.read_resume_depth = wrong.read_pause_depth;
    CHECK(refused([&] { NetworkServer never(packets, wrong); }) == "read_resume_depth must be below read_pause_depth");
    server.set_kick_packet(Packet::of(Empty{}));
    CHECK(!refused([&] { server.set_kick_packet(Packet::of(Stranger{})); }).empty());
    CHECK(here.text() == "LOCAL:host-net-test" && NetAddress::tcp("a", 5).text() == "TCP:a:5" && NetAddress::tcp_bind(0).text() == "TCP::0");
}

}  // namespace

int main() {
    test_packets();
    test_attachments();
    test_failing_receivers_and_budgets();
    test_closing();
    test_malformed();
    test_broadcasts();
    test_batches();
    test_arrival_times();
    test_what_cannot_be_sent();
    test_failures();
    return finish("host_net");
}
