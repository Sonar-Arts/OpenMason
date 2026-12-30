#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/services.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

using Socket = MeshState::Socket;

Value view(const Socket& s) {
    const std::span all(s.placed);
    return Fields().add("id", s.id).add("name", s.name).unless_empty("parentPartId", s.part).unless_empty("parentPartName", s.part_name).add("modelRoot", s.part.empty())
        .add("position", exact(all.subspan(0, 3))).add("rotation", exact(all.subspan(3, 3))).add("scale", exact(all.subspan(6, 3)));
}

// By its id, or its name in any case: a game looks sockets up like that.
const Socket* find(const MeshState& s, std::string_view given) {
    if (const int place = s.socket(given); place >= 0) return &s.sockets[static_cast<std::size_t>(place)];
    const auto named = std::ranges::find_if(s.sockets, [&](const Socket& x) { return lower(x.name) == lower(given); });
    return named != s.sockets.end() ? &*named : nullptr;
}

// Returns the part's place, -1 for the model itself.
int belong(const MeshState& s, Socket& socket, const std::optional<std::string>& part) {
    socket.part.clear(), socket.part_name.clear();
    if (!part) return -1;
    const int place = find_part(s, *part);
    if (place < 0) throw Refusal("Part not found: " + *part);
    socket.part = s.parts[static_cast<std::size_t>(place)].id;
    socket.part_name = s.parts[static_cast<std::size_t>(place)].name;
    return place;
}

constexpr std::array<std::string_view, 3> kPlaced{"position", "rotation", "scale"};
using Placed = std::array<std::optional<std::array<float, 3>>, 3>;  // in this order

Placed placed_of(const Value& args) {
    Placed out;
    for (std::size_t k = 0; k < out.size(); ++k) out[k] = vec3_of(args, kPlaced[k]);
    return out;
}

void place(Socket& s, const Placed& to) {
    for (std::size_t k = 0; k < to.size(); ++k) {
        if (to[k]) std::ranges::copy(*to[k], s.placed.begin() + static_cast<std::ptrdiff_t>(k * 3));
    }
}

class Sockets {
public:
    explicit Sockets(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply list() const {
        return on([](MeshDocument& d) -> Reply {
            Array out;
            const auto now = d.state();
            for (const Socket& s : now->sockets) out.push_back(view(s));
            return out;
        });
    }

    Reply get(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const Socket* const socket = find(*s, given);
            return socket ? view(*socket) : Value();
        });
    }

    Reply create(const Value& args) const {
        Socket socket;
        socket.name = need_text(args, "name");
        const auto part = text_of(args, "parent_part");
        const Placed placed = placed_of(args);
        return on([&](MeshDocument& d) -> Reply {
            const int host = belong(*d.state(), socket, part);
            if (float world[16]; host >= 0 && med_part_world(d.model(), host, world) >= 0) std::copy_n(world + 12, 3, socket.placed.begin());
            place(socket, placed);
            d.edit("Create Socket: " + socket.name, [&](MeshDocument::Edit& e) {
                socket.id = e.new_id();
                put_socket(e, socket);
            });
            choose(socket.id);
            return view(socket);
        });
    }

    Reply remove(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const Socket* const socket = find(*s, given);
            if (!socket) return false;
            remove_socket(d, socket->id);
            if (desk_->choice().socket == socket->id) choose({});
            return true;
        });
    }

    Reply rename(const Value& args) const {
        const std::string given = need_text(args, "id_or_name"), name = need_text(args, "new_name");
        return change(given, "Rename Socket", [&](const MeshState&, Socket& s) { s.name = name; });
    }

    Reply transform(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        const Placed placed = placed_of(args);
        return change(given, "Set Socket Transform", [&](const MeshState&, Socket& s) { place(s, placed); });
    }

    Reply attach(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        const auto part = text_of(args, "parent_part");
        return change(given, "Set Socket Parent", [&](const MeshState& all, Socket& s) { belong(all, s, part); });
    }

    Reply select(const Value& args) const {
        const auto given = text_of(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const Socket* const socket = given ? find(*s, *given) : nullptr;
            if (given && !socket) return false;
            choose(socket ? socket->id : "");
            return true;
        });
    }

    Reply clear() const {
        return on([&](MeshDocument& d) -> Reply {
            d.edit("Clear Sockets", [](MeshDocument::Edit& e) {
                for (int i = med_socket_count(e.model()); i-- > 0;) e.check(med_socket_remove(e.model(), i, e.change()));
            });
            choose({});
            return true;
        });
    }

private:
    template <typename F>
    Reply on(F&& what) const {
        return main_.run([&]() -> Reply { return what(*need_model(desk_)); });
    }
    template <typename F>
    Reply change(const std::string& given, const std::string& label, F&& how) const {
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const Socket* const found = find(*s, given);
            if (!found) return Value();
            Socket socket = *found;
            how(*s, socket);
            change_socket(d, socket, label);
            return view(socket);
        });
    }
    void choose(const std::string& socket) const {
        ModelDesk::Choice c = desk_->choice();
        c.socket = socket;
        desk_->choose(c);
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

ToolGroup socket_tools(const Services& s) {
    ToolGroup g = contract_group("core.attachments");
    const Sockets a(s);
    g.handle("attach_list", [a](const Value&) { return a.list(); });
    g.handle("attach_get", [a](const Value& v) { return a.get(v); });
    g.handle("attach_create", [a](const Value& v) { return a.create(v); });
    g.handle("attach_delete", [a](const Value& v) { return a.remove(v); });
    g.handle("attach_rename", [a](const Value& v) { return a.rename(v); });
    g.handle("attach_set_transform", [a](const Value& v) { return a.transform(v); });
    g.handle("attach_set_parent", [a](const Value& v) { return a.attach(v); });
    g.handle("attach_select", [a](const Value& v) { return a.select(v); });
    g.handle("attach_clear", [a](const Value&) { return a.clear(); });
    return g;
}

}  // namespace mason::editor::agent
