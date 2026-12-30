#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/services.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

using Bone = MeshState::Bone;

const Bone& at(const MeshState& s, int place) { return s.bones[static_cast<std::size_t>(place)]; }

Value place_of(const MeshDocument& d, int bone, bool tail) {
    const Mat4 m = bone_frame(d, bone, tail);
    return exact(std::span(m).subspan(12, 3));
}

// headWorld and tailWorld are in the space of the model at rest, everything else in that of the parent's tail.
Value view(const MeshDocument& d, int place) {
    const auto s = d.state();
    const Bone& b = at(*s, place);
    const std::span all(b.placed);
    return Fields().add("id", b.id).add("name", b.name).unless_empty("parentBoneId", b.parent).add("root", b.parent.empty())
        .add("origin", exact(all.subspan(0, 3))).add("position", exact(all.subspan(3, 3))).add("rotation", exact(all.subspan(6, 3))).add("endpoint", exact(all.subspan(9, 3)))
        .add("headWorld", place_of(d, place, false)).add("tailWorld", place_of(d, place, true));
}

// Bones and parts are one hierarchy: either may hang from the other.
std::string parent_named(const MeshState& s, const std::string& given) {
    if (const int b = find_bone(s, given); b >= 0) return at(s, b).id;
    if (const int p = find_part(s, given); p >= 0) return s.parts[static_cast<std::size_t>(p)].id;
    throw Refusal("Parent not found (no bone or part named): " + given);
}

bool hangs_from(const MeshState& s, std::string node, const std::string& from) {
    for (std::size_t steps = s.bones.size() + s.parts.size() + 2; !node.empty() && steps > 0; --steps) {
        if (node == from) return true;
        if (const int b = s.bone(node); b >= 0) node = at(s, b).parent;
        else if (const int p = s.part(node); p >= 0) node = s.parts[static_cast<std::size_t>(p)].parent;
        else break;
    }
    return false;
}

constexpr std::array<std::string_view, 4> kPlaced{"origin", "position", "rotation", "endpoint"};
using Placed = std::array<std::optional<std::array<float, 3>>, 4>;  // in this order

Placed placed_of(const Value& args) {
    Placed out;
    for (std::size_t k = 0; k < out.size(); ++k) out[k] = vec3_of(args, kPlaced[k]);
    return out;
}

void place(Bone& b, const Placed& to) {
    for (std::size_t k = 0; k < to.size(); ++k) {
        if (to[k]) std::ranges::copy(*to[k], b.placed.begin() + static_cast<std::ptrdiff_t>(k * 3));
    }
}

class Bones {
public:
    explicit Bones(const Services& s) : main_(s.main), desk_(s.models) {}

    Reply list() const {
        return on([](MeshDocument& d) -> Reply {
            Array out;
            for (int i = 0; i < med_bone_count(d.model()); ++i) out.push_back(view(d, i));
            return out;
        });
    }

    Reply get(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const int b = find_bone(*d.state(), given);
            return b >= 0 ? view(d, b) : Value();
        });
    }

    Reply create(const Value& args) const {
        const std::string name = need_text(args, "name");
        const auto parent = text_of(args, "parent_bone_id");
        const Placed placed = placed_of(args);
        return on([&](MeshDocument& d) -> Reply {
            Bone b{{}, name, parent ? parent_named(*d.state(), *parent) : "", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0}};
            place(b, placed);
            d.edit("Create Bone: " + name, [&](MeshDocument::Edit& e) {
                b.id = e.new_id();
                put_bone(e, b);
            });
            return view(d, d.state()->bone(b.id));
        });
    }

    Reply remove(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const int b = find_bone(*s, given);
            if (b < 0) return false;
            remove_bone(d, at(*s, b).id);
            forget(at(*s, b).id);
            return true;
        });
    }

    Reply rename(const Value& args) const {
        const std::string given = need_text(args, "id_or_name"), name = need_text(args, "new_name");
        return change(given, "Rename Bone", [&](const MeshState&, Bone& b) { b.name = name; });
    }

    Reply transform(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        const Placed placed = placed_of(args);
        return change(given, "Set Bone Transform", [&](const MeshState&, Bone& b) { place(b, placed); });
    }

    Reply attach(const Value& args) const {
        const std::string given = need_text(args, "id_or_name");
        const auto parent = text_of(args, "parent_id_or_name");
        return change(given, "Set Bone Parent", [&](const MeshState& s, Bone& b) {
            const std::string to = parent ? parent_named(s, *parent) : "";
            if (to == b.id) throw Refusal("A bone cannot be its own parent");
            if (hangs_from(s, to, b.id)) throw Refusal("Refusing to parent '" + b.name + "' under its own descendant");
            b.parent = to;
        });
    }

    // The part keeps its numbers and so goes along to the bone's tail; the panel's "bind" moves the tail instead.
    Reply bind(const Value& args) const {
        const std::string part = need_text(args, "part"), bone = need_text(args, "bone");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const int p = find_part(*s, part);
            if (p < 0) throw Refusal("Part not found: " + part);
            const int b = find_bone(*s, bone);
            if (b < 0) throw Refusal("Bone not found: " + bone);
            const MeshState::Part& hung = s->parts[static_cast<std::size_t>(p)];
            const Bone& from = at(*s, b);
            if (hangs_from(*s, from.id, hung.id)) throw Refusal("Refusing to bind part '" + hung.name + "' to a bone that hangs under it (cycle)");
            d.edit("Bind Part to Bone", [&](MeshDocument::Edit& e) { e.check(med_part_attach(e.model(), p, from.id.c_str(), e.change())); });
            if (d.state()->parts[static_cast<std::size_t>(p)].parent != from.id) throw Refusal("Could not bind part '" + hung.name + "' to the bone");
            return Fields().add("partId", hung.id).add("partName", hung.name).add("boneId", from.id).add("boneName", from.name);
        });
    }

    Reply select(const Value& args) const {
        const auto given = text_of(args, "id_or_name");
        return on([&](MeshDocument& d) -> Reply {
            const auto s = d.state();
            const int b = given ? find_bone(*s, *given) : -1;
            if (given && b < 0) return false;
            ModelDesk::Choice c = desk_->choice();
            c.bone = given ? at(*s, b).id : "";
            desk_->choose(c);
            return true;
        });
    }

    Reply clear() const {
        return on([&](MeshDocument& d) -> Reply {
            d.edit("Clear Bones", [](MeshDocument::Edit& e) {
                for (int i = med_bone_count(e.model()); i-- > 0;) e.check(med_bone_remove(e.model(), i, e.change()));
            });
            forget({});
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
            const int place = find_bone(*s, given);
            if (place < 0) return Value();
            Bone b = at(*s, place);
            how(*s, b);
            change_bone(d, b, label);
            return view(d, place);
        });
    }
    void forget(const std::string& bone) const {  // "": whichever is chosen
        ModelDesk::Choice c = desk_->choice();
        if (c.bone.empty() || (!bone.empty() && c.bone != bone)) return;
        c.bone.clear();
        desk_->choose(c);
    }

    MainThread& main_;
    ModelDesk* desk_;
};

}  // namespace

ToolGroup bone_tools(const Services& s) {
    ToolGroup g = contract_group("core.bones");
    const Bones b(s);
    g.handle("bone_list", [b](const Value&) { return b.list(); });
    g.handle("bone_get", [b](const Value& a) { return b.get(a); });
    g.handle("bone_create", [b](const Value& a) { return b.create(a); });
    g.handle("bone_delete", [b](const Value& a) { return b.remove(a); });
    g.handle("bone_rename", [b](const Value& a) { return b.rename(a); });
    g.handle("bone_set_transform", [b](const Value& a) { return b.transform(a); });
    g.handle("bone_set_parent", [b](const Value& a) { return b.attach(a); });
    g.handle("bone_bind_part", [b](const Value& a) { return b.bind(a); });
    g.handle("bone_select", [b](const Value& a) { return b.select(a); });
    g.handle("bone_clear", [b](const Value&) { return b.clear(); });
    return g;
}

}  // namespace mason::editor::agent
