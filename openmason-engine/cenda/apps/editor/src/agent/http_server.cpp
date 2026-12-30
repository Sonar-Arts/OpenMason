#include "agent/http_server.hpp"

#include "core/files.hpp"
#include "core/log.hpp"

#include <httplib.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace mason::editor::agent {

namespace {

constexpr const char* kSession = "Mcp-Session-Id";
constexpr const char* kEvents = "text/event-stream";
constexpr std::string_view kListChanged = R"({"jsonrpc":"2.0","method":"notifications/tools/list_changed"})";
constexpr auto kKeepAlive = std::chrono::seconds(15);  // so a client that is gone is noticed

std::string event(std::string_view json) { return "event: message\ndata: " + std::string(json) + "\n\n"; }

bool takes_events(const httplib::Request& r) {
    for (std::size_t i = 0; i < r.get_header_value_count("Accept"); ++i) {
        if (lower(r.get_header_value("Accept", "", i)).contains(kEvents)) return true;
    }
    return false;
}

std::string session_of(const httplib::Request& r) {
    const std::string s = r.get_header_value(kSession);
    return s.find_first_not_of(" \t") == std::string::npos ? "" : s;
}

}  // namespace

struct HttpServer::State {
    explicit State(Router& r) : router(r) {}

    // What a client that listens is to be told.
    struct Stream {
        std::deque<std::string> waiting;
        bool ended = false;
    };

    Router& router;
    httplib::Server server;
    std::thread thread;
    std::mutex mutex;
    std::condition_variable changed;
    std::multimap<std::string, std::shared_ptr<Stream>> streams;  // by session
    bool stopping = false;

    // False when nobody of this session listens.
    bool tell(const std::string& session, std::string_view json) {
        const std::lock_guard lock(mutex);
        const auto [from, to] = streams.equal_range(session);
        for (auto s = from; s != to; ++s) s->second->waiting.emplace_back(json);
        changed.notify_all();
        return from != to;
    }

    void end(const std::string* session) {  // null: all
        const std::lock_guard lock(mutex);
        for (auto& [id, stream] : streams) {
            if (!session || id == *session) stream->ended = true;
        }
        changed.notify_all();
    }

    void post(const httplib::Request& request, httplib::Response& response) {
        const std::string session = session_of(request);
        const Router::Outcome out = router.handle(request.body, session, request.get_param_value("tools"));
        if (!out.session.empty()) response.set_header(kSession, out.session);
        if (out.response.empty()) {
            response.status = 202;
            response.set_content("Accepted", "text/plain; charset=utf-8");
        } else if (out.list_changed && !tell(session, kListChanged) && takes_events(request)) {
            // Nobody listens: the answer brings the news along.
            response.set_content(event(kListChanged) + event(out.response), kEvents);
        } else {
            response.set_content(out.response, "application/json");
        }
    }

    void listen(const httplib::Request& request, httplib::Response& response) {
        if (!takes_events(request)) {
            response.status = 405;
            response.set_content("Method Not Allowed", "text/plain; charset=utf-8");
            return;
        }
        const auto stream = std::make_shared<Stream>();
        const std::string session = session_of(request);
        {
            const std::lock_guard lock(mutex);
            stream->ended = stopping;
            streams.emplace(session, stream);
        }
        response.set_header("Cache-Control", "no-cache");
        response.set_chunked_content_provider(
            kEvents,
            [this, stream, begun = false](std::size_t, httplib::DataSink& sink) mutable {
                std::string text;
                if (!begun) {
                    begun = true;
                    text = ": open\n\n";
                } else {
                    std::unique_lock lock(mutex);
                    changed.wait_for(lock, kKeepAlive, [&] { return stream->ended || !stream->waiting.empty(); });
                    if (stream->ended) {
                        sink.done();
                        return true;
                    }
                    for (const std::string& m : stream->waiting) text += event(m);
                    if (stream->waiting.empty()) text = ": keepalive\n\n";
                    stream->waiting.clear();
                }
                return sink.write(text.data(), text.size());
            },
            [this, stream](bool) {
                const std::lock_guard lock(mutex);
                std::erase_if(streams, [&](const auto& s) { return s.second == stream; });
            });
    }
};

HttpServer::HttpServer(Router& router) : state_(std::make_unique<State>(router)) {
    State& s = *state_;
    // A stream keeps its thread, and so does a call that waits for an answer of somebody.
    s.server.new_task_queue = [] { return new httplib::ThreadPool(8, 256); };
    s.server.set_tcp_nodelay(true);
    s.server.set_read_timeout(std::chrono::seconds(30));
    s.server.set_keep_alive_timeout(30);
    // httplib lets several programs share a port. Then half of an agent's calls would go to another editor.
    s.server.set_socket_options([](socket_t sock) {
        const int yes = 1;
#ifdef _WIN32
        ::setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof yes);
#else
        ::setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#endif
    });
    s.server.set_default_headers({{"Access-Control-Allow-Origin", "*"},
                                  {"Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS"},
                                  {"Access-Control-Allow-Headers", "Content-Type, Accept, Mcp-Session-Id, Mcp-Protocol-Version, Last-Event-ID"},
                                  {"Access-Control-Expose-Headers", kSession}});
    s.server.set_exception_handler([](const httplib::Request&, httplib::Response& response, std::exception_ptr error) {
        try {
            std::rethrow_exception(error);
        } catch (const std::exception& e) {
            log_error("An agent's request failed: {}", e.what());
        } catch (...) {
            log_error("An agent's request failed");
        }
        response.status = 500;
        response.set_content("Internal Server Error", "text/plain; charset=utf-8");
    });
    s.server.Post("/mcp", [&s](const httplib::Request& q, httplib::Response& r) { s.post(q, r); });
    s.server.Get("/mcp", [&s](const httplib::Request& q, httplib::Response& r) { s.listen(q, r); });
    s.server.Options("/mcp", [](const httplib::Request&, httplib::Response& r) { r.status = 204; });
    s.server.Delete("/mcp", [&s](const httplib::Request& q, httplib::Response& r) {
        if (const std::string session = session_of(q); !session.empty()) {
            s.router.close_session(session);
            s.end(&session);
        }
        r.set_content("OK", "text/plain; charset=utf-8");
    });
}

HttpServer::~HttpServer() { stop(); }

bool HttpServer::start(int port, std::string* error) {
    State& s = *state_;
    const int bound = port == 0 ? s.server.bind_to_any_port("127.0.0.1") : s.server.bind_to_port("127.0.0.1", port) ? port : -1;
    if (bound <= 0) {
        if (error) *error = "port " + std::to_string(port) + " is taken";
        return false;
    }
    port_ = bound;
    s.thread = std::thread([&s] { s.server.listen_after_bind(); });
    s.server.wait_until_ready();
    return true;
}

void HttpServer::stop() {
    State& s = *state_;
    if (!s.thread.joinable()) return;
    {
        const std::lock_guard lock(s.mutex);
        s.stopping = true;
    }
    s.end(nullptr);
    s.server.stop();
    s.thread.join();
    port_ = 0;
}

}  // namespace mason::editor::agent
