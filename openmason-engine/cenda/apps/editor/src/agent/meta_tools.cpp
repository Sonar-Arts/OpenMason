// model_summary, and undo and redo in what is open. describe_api: handle_guide (guide.hpp).
#include "agent/args.hpp"
#include "agent/model_desk.hpp"
#include "agent/model_parts.hpp"
#include "agent/services.hpp"

#include <algorithm>

namespace mason::editor::agent {

namespace {

class Meta {
public:
    explicit Meta(const Services& s) : main_(s.main), desk_(s.models), history_(s.history) {}

    Reply summary() const {
        return main_.run([&]() -> Reply {
            const auto d = desk_ ? desk_->model() : nullptr;
            const auto s = d ? d->state() : nullptr;
            if (!s || s->parts.empty()) return Object{{"loaded", false}};
            ModelDigest digest = model_digest(*d);
            Fields out;
            out.add("loaded", true).add("totals", std::move(digest.totals));
            if (!digest.bbox.is_null()) out.add("bbox", std::move(digest.bbox));
            out.add("parts", std::move(digest.parts));
            const auto list = [&](const char* key, Array rows) {
                if (!rows.empty()) out.add(key, std::move(rows));
            };
            list("bones", bones(*s));
            list("sockets", sockets(*s));
            add_skin(*s, out);
            list("selection", selection(*s));
            return out;
        });
    }

    Reply step(const Value& args, bool back) const {
        const std::vector<std::string> domains{"model", "texture", "bone", "skin", "morph", "attach", "anim"};
        const std::string domain = lower(stripped(text_of(args, "domain").value_or("model")));
        if (!std::ranges::contains(domains, domain)) throw invalid_choice("domain", domain, domains);
        return main_.run([&]() -> Reply {
            History& h = history(domain);
            return back ? h.can_undo() && h.undo() : h.can_redo() && h.redo();
        });
    }

private:
    // A model has one history for all of it, so that five of the domains mean the same one.
    History& history(const std::string& domain) const {
        if (domain != "texture" && domain != "anim") return need_model(desk_)->history();
        if (History* const h = history_ ? history_(domain) : nullptr) return *h;
        throw Refusal(domain == "anim" ? "no animation is open: anim_new or anim_open first"
                                      : "No texture is open in the texture editor — tex_open_editor (face_id, or width+height) or tex_load_project first");
    }

    static Array bones(const MeshState& s) {
        Array out;
        for (const MeshState::Bone& b : s.bones) {
            const int parent = s.bone(b.parent);
            out.push_back(Fields().add("name", b.name).unless_empty("parent", parent >= 0 ? s.bones[static_cast<std::size_t>(parent)].name : ""));
        }
        return out;
    }

    static Array sockets(const MeshState& s) {
        Array out;
        for (const MeshState::Socket& a : s.sockets) {
            const int part = s.part(a.part);
            out.push_back(Fields().add("name", a.name).unless_empty("part", part >= 0 ? s.parts[static_cast<std::size_t>(part)].name : a.part_name));
        }
        return out;
    }

    static void add_skin(const MeshState& s, Fields& out) {
        int weighted = 0;
        Array parts;
        for (const MeshState::Part& p : s.parts) {
            if (p.weighted == 0) continue;
            weighted += p.weighted;
            parts.push_back(p.name);
        }
        if (weighted > 0) out.add("skin", Object{{"weighted", weighted}, {"parts", std::move(parts)}});
    }

    Array selection(const MeshState& s) const {
        Array out;
        for (const std::string& id : desk_->choice().parts) {
            if (const int part = s.part(id); part >= 0) out.push_back(s.parts[static_cast<std::size_t>(part)].name);
        }
        return out;
    }

    MainThread& main_;
    ModelDesk* desk_;
    std::function<History*(std::string_view)> history_;
};

}  // namespace

ToolGroup meta_tools(const Services& s) {
    ToolGroup g = contract_group("core.meta");
    const Meta m(s);
    g.handle("model_summary", [m](const Value&) { return m.summary(); });
    g.handle("undo", [m](const Value& a) { return m.step(a, true); });
    g.handle("redo", [m](const Value& a) { return m.step(a, false); });
    return g;
}

}  // namespace mason::editor::agent
