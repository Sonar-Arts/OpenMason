// The previews of the open animation and the open graph against what the Java editor answered to the same calls, and what they hand on to be drawn.

#include "editor_agent_motion.hpp"
#include "editor_agent_viewport.hpp"

using namespace agent_test;

namespace {

// With some of the game's items to hold.
struct Previews {
    Motion m;
    HeadlessView view;
    HeldItems items{m.known, m.targets};
    ToolBox box;

    explicit Previews(const std::string& name) : m(name) {
        CHECK(write_file(m.home / "settings/stonebreak.properties", write_properties({{"resources", to_utf8(fs::absolute(fs::path(MASON_EDITOR_FIXTURES) / "held_items"))}}, "")));
        view.items = &items;
        const Services s{.main = m.base.main, .files = m.files, .view = &view, .animations = &m.animations, .graphs = &m.graphs, .characters = &m.characters};
        box.add(viewport_tools(s)), box.add(animation_tools(s)), box.add(graph_tools(s)), box.add(character_tools(s));
    }
    Value call(const std::string& tool, Object args = {}) {
        const Value out = agent_test::call(box, tool, Value(std::move(args)));
        if (!out.find("value") && !out.find("picture")) std::fprintf(stderr, "%s: %s\n", tool.c_str(), out["error"].as_string().c_str()), ++failures;
        return out["value"];
    }
    void open_walking() { call("anim_open", {{"path", m.in("Clips/Walking.omanim")}, {"model", m.in("Models/goblin.omo")}}); }
};

void test_recorded() {
    Previews p("view-previews");
    Replay(p.box, p.m.home).run(fixtures() / "view_previews.json");
}

// Somebody who works on the clip or the graph sees nothing of it.
void test_nothing_moves() {
    Previews p("view-still");
    p.open_walking();
    auto& a = static_cast<HeadlessAnimations::Open&>(*p.m.animations.animation());
    a.player.seek(0.25f);
    p.call("viewport_capture", {{"view", "animation"}});
    const std::vector<float> now = p.view.last.skin;
    p.call("viewport_capture", {{"view", "animation"}, {"times", Array{0, 0.5, 0.6}}, {"width", 64}, {"height", 64}});
    CHECK(p.view.pictures == 4 && p.view.last.skin != now && a.player.time() == 0.25f);
    p.call("viewport_capture", {{"view", "animation"}});
    CHECK(p.view.last.skin == now && !a.unsaved());

    p.call("char_open", {{"model", p.m.in("Models/goblin.omo")}}), p.call("char_auto_map"), p.call("char_save");
    p.call("animgraph_open", {{"path", p.m.in("Graphs/preview.omanimgraph")}});
    GraphPreview& g = p.m.graphs.preview(*p.m.graphs.graph());
    p.call("viewport_eyes", {{"view", "animgraph"}, {"enabled", true}});
    CHECK(g.running() && !g.first_person() && g.debug().time == 0);
}

void test_what_shows() {
    Previews p("view-shows");
    p.open_walking();
    const auto look = [&](Object how) {
        how.emplace_back("view", "animation");
        p.call("viewport_preview", std::move(how));
        p.call("viewport_capture", {{"view", "animation"}});
        return std::ref(p.view.last);
    };
    const PreviewPicture& all = look({});
    CHECK(all.model && !all.skin.empty() && all.lines && all.parts.empty() && all.width == 1024 && all.height == 576);
    const std::string head = p.m.animations.animation()->model().model().parts.at(1).name;
    const PreviewPicture& less = look({{"hide_parts", Array{head}}, {"hide_groups", Array{"covered"}}});
    CHECK(less.parts.size() == less.model->model().parts.size() && less.parts[0] && !less.parts[1] && less.hidden_groups == std::vector<std::string>{"covered"});
    CHECK(look({{"mesh", false}}).get().skin.empty());
}

}  // namespace

int main() {
    test_recorded();
    test_nothing_moves();
    test_what_shows();
    if (failures) std::fprintf(stderr, "%d failures\n", failures.load());
    return failures ? 1 : 0;
}
