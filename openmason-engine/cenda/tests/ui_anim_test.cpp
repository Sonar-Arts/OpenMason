// Transitions, clips, tweens and state machines against a trace of the Java runtime, then what a trace cannot show.
//
// fixtures/ui/anim/trace.bin is one encoded value: documents and runs of [operation, hash]. The hash covers the whole
// visible state after the operation: result, notices, findings, machine states and every element's style.
// `ui_anim <file>` writes that state as text, to compare with what the generator writes.
#include "animation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

using Lines = std::vector<std::string>;
constexpr int64_t kFirst = int64_t{1} << 40;

std::string shown(const Value& v) {
    if (v.string() != nullptr) return "'" + *v.string() + "'";
    if (v.number() != nullptr) return java_text(*v.number());
    if (v.boolean() != nullptr) return *v.boolean() ? "true" : "false";
    return std::string(v.type_name());
}

struct Fixture {
    Context context;
    std::vector<std::shared_ptr<const Document>> documents;

    explicit Fixture(const Value& all) {
        context.widgets = WidgetTable::read(*all.field("widgets"));
        context.component = [button = read_document(*all.field("component"))](const std::string&) { return button; };
        for (const Value& d : *all.field("documents")->array()) documents.push_back(read_document(d));
    }
};

// One instance following operations.
struct Player {
    explicit Player(Fixture f) : fixture(std::move(f)), ui(fixture.documents[0], fixture.context), motion(ui) {
        ui.hooks.base_changed = [this](Element& e, const ComputedStyle& before, const ComputedStyle& after) { motion.animator.base_changed(e, before, after); };
        ui.hooks.forgotten = [this](const std::string& key) { motion.animator.forget(key); };
        for (auto& owner : owners) owner = motion.animator.new_owner();
        owners[0] = 0;
        ui.resolve_styles();
    }

    const Fixture fixture;
    Instance ui;
    Motion motion;
    Animator::Owner owners[3];
    Lines notices;
    std::vector<Diagnostic> seen;
    int64_t last = kFirst - 1;

    Listener listener() {
        return [this](int64_t token, Signal signal, const std::string& event) {
            const std::string id = std::to_string(token - kFirst);
            notices.push_back(signal == Signal::kEvent ? "event " + id + " " + event : (signal == Signal::kStopped ? "stopped " : "finished ") + id);
        };
    }

    Element& element(const Array& op) {
        Element* e = ui.find(*op[1].string());
        if (e == nullptr) throw std::invalid_argument("gone");
        return *e;
    }

    // Reads the options tweens and plays share.
    template <typename Options>
    static void read(const Value& v, Options& o) {
        if (const Value* clock = v.field("clock")) o.clock = *clock->string();
        o.fill = v.field("release") != nullptr ? Fill::kRelease : Fill::kHold;
        o.add = v.field("add") != nullptr;
    }

    std::string run(const Array& op) {
        const std::string& kind = *op[0].string();
        const auto number = [&](std::size_t i) { return *op[i].number(); };
        const auto text = [&](std::size_t i) { return *op[i].string(); };
        const auto token = [&](std::size_t i) { return kFirst + static_cast<int64_t>(number(i)); };
        const auto owner = [&](std::size_t i) { return owners[static_cast<std::size_t>(number(i))]; };
        const auto yes = [](bool b) { return std::string(b ? "true" : "false"); };
        const auto option = [&](std::size_t i, const char* name, double fallback) {
            const Value* v = op[i].field(name);
            return v == nullptr ? fallback : *v->number();
        };
        Animator& a = motion.animator;
        if (kind == "frame") {
            motion.advance(number(1));
            ui.resolve_styles();
        } else if (kind == "clock") {
            if (op[3].is_true()) motion.clocks.advance(text(1), number(2));
            else motion.clocks.set(text(1), number(2));
            return java_text(motion.clocks.now(text(1)));
        } else if (kind == "tween") {
            TweenOptions o;
            read(op[6], o);
            o.delay = option(6, "delay", 0);
            if (const Value* from = op[6].field("from")) o.from.insert(from->object()->begin(), from->object()->end());
            Easing easing;
            if (const Array* c = op[5].array()) easing.bezier = {*(*c)[0].number(), *(*c)[1].number(), *(*c)[2].number(), *(*c)[3].number()};
            else easing.curve = *from_word<Easing::Curve>(text(5));
            const Array* empty = op[3].array();  // an empty table encodes as an array
            const ValueMap targets = empty != nullptr ? ValueMap() : ValueMap(op[3].object()->begin(), op[3].object()->end());
            last = a.tween(owner(1), text(2), targets, number(4), easing, o, listener());
            return "token " + std::to_string(last - kFirst);
        } else if (kind == "play") {
            const auto scope = std::ranges::find(ui.scopes(), text(2), &AuthoringScope::key);
            const auto& clips = scope->document->animations->clips;
            const auto clip = clips.find(text(3));
            if (clip == clips.end()) return "no clip";
            PlayOptions o;
            read(op[4], o);
            o.speed = option(4, "speed", 1);
            o.blend = option(4, "blend", 0);
            o.at = option(4, "at", 0);
            o.restart = op[4].field("keep") == nullptr;
            if (const Value* loop = op[4].field("loop")) o.loop = from_word<Loop>(*loop->string());
            last = a.play(owner(1), clip->second, scope->key, o, listener());
            return "token " + std::to_string(last - kFirst);
        } else if (kind == "stop") {
            return yes(a.stop(token(1), static_cast<StopMode>(static_cast<int>(number(2)))));
        } else if (kind == "seek") {
            return yes(a.seek(token(1), number(2)));
        } else if (kind == "speed") {
            return yes(a.set_speed(token(1), number(2)));
        } else if (kind == "tokens") {
            std::string out;
            for (const int64_t t : a.clip_tokens(owner(1), text(2))) out += (out.empty() ? "" : ", ") + std::to_string(t - kFirst);
            return "[" + out + "]";
        } else if (kind == "release") {
            a.release(text(1), text(2));
        } else if (kind == "releaseHeld") {
            a.release_held(owner(1), number(2) < 0 ? 0 : token(2));
        } else if (kind == "clear") {
            a.clear(owner(1));
        } else if (kind == "state") {
            element(op).set_state(text(2), op[3].is_true());
        } else if (kind == "class") {
            element(op).write_class(text(2), op[3].is_true());
        } else if (kind == "style") {
            element(op).write_style(text(2), op[3]);
        } else if (kind == "prop") {
            return yes(element(op).write_prop(text(2), op[3]));
        } else if (kind == "machine") {
            return yes(motion.machines.set(text(1), text(2), text(3), listener()) > 0);
        } else if (kind == "recycle") {
            motion.recycled(element(op));
        } else if (kind == "insert") {
            ui.insert(element(op), static_cast<int>(number(2)), fixture.documents[3]->root->children[static_cast<std::size_t>(number(3))]);
        } else if (kind == "remove") {
            ui.remove(element(op));
        } else if (kind == "reload") {
            ui.reload(fixture.documents[static_cast<std::size_t>(number(1))]);
        } else if (kind == "reduce") {
            ui.set_reduced_motion(op[1].is_true());
        } else {
            throw std::logic_error(kind);
        }
        return {};
    }

    Lines step(const Array& op) {
        notices.clear();
        std::string result;
        try {
            result = run(op);
        } catch (const std::invalid_argument& e) {
            result = std::string("! ") + e.what();
        }
        Lines out{"= " + result};
        // Several interrupted at once: Java tells them in the order of a hash map.
        if (*op[0].string() == "releaseHeld" || *op[0].string() == "reload") std::ranges::sort(notices);
        out.insert(out.end(), notices.begin(), notices.end());
        Lines found;
        for (const Diagnostic& d : ui.diagnostics()) {
            if (std::ranges::find(seen, d) != seen.end()) continue;
            seen.push_back(d);
            found.push_back("? " + d.code + " " + d.element + " " + d.message);
        }
        std::ranges::sort(found);
        out.insert(out.end(), found.begin(), found.end());
        std::string states = "machines";
        for (const AuthoringScope& s : ui.scopes()) {
            for (const auto& [id, machine] : s.document->animations->machines) states += " " + s.key + "." + id + "=" + *motion.machines.state(s.key, id);
        }
        out.push_back(states);
        const Animator& a = motion.animator;
        out.push_back("count " + std::to_string(a.active()) + " " + std::to_string(a.transitions()) + " " + std::to_string(a.channels()) + (a.animating() ? " true" : " false"));
        std::string times = "elapsed";
        for (int64_t t = std::max(kFirst, last - 3); t <= last; t++) times += (a.running(t) ? " true " : " false ") + java_text(a.elapsed(t));
        out.push_back(times);
        for (const Element* e : ui.elements()) {
            for (const auto& [name, value] : e->style().values) out.push_back(e->key + " " + name + "=" + shown(value));
            for (const auto& [name, property] : e->widget.properties) {
                if (e->layer_prop(Layer::kAnimation, name) != nullptr) out.push_back(e->key + " prop:" + name + "=" + shown(e->prop(name)));
            }
        }
        return out;
    }
};

double hash(const Lines& lines) {
    uint64_t h = 0xcbf29ce484222325u;
    const auto mix = [&h](char c) { h = (h ^ static_cast<uint8_t>(c)) * 0x100000001b3u; };
    for (const std::string& l : lines) {
        for (const char c : l) mix(c);
        mix('\n');
    }
    return static_cast<double>(h >> 12);
}

void replay(const Value& all, std::ofstream& dump) {
    const Fixture fixture(all);
    int steps = 0;
    for (const Value& run : *all.field("runs")->array()) {
        Player player(fixture);
        const Array& ops = *run.field("steps")->array();
        for (std::size_t i = 0; i < ops.size(); i++, steps++) {
            const Array& step = *ops[i].array();
            const Lines lines = player.step(*step[0].array());
            if (dump.is_open()) {
                dump << "## " << *run.field("name")->string() << " " << *(*step[0].array())[0].string() << "\n";
                for (const std::string& l : lines) dump << l << "\n";
            } else if (hash(lines) != *step[1].number()) {
                if (std::getenv("MASON_UI_REFREEZE") != nullptr) {  // fixtures/ui/refreeze.py reads this
                    std::printf("REFREEZE\t%s\t%zu\thash\t%.0f\t%s\n", run.field("name")->string()->c_str(), i, hash(lines), (*step[0].array())[0].string()->c_str());
                    continue;
                }
                std::fprintf(stderr, "FAIL %s step %zu (%s) differs\n", run.field("name")->string()->c_str(), i, (*step[0].array())[0].string()->c_str());
                failures++;
                break;
            }
        }
    }
    CHECK(steps > 1000);
}

// A box with these animations.
std::unique_ptr<Player> screen(const Fixture& f, Value animations, Value machines) {
    Fixture own = f;
    own.documents[0] = read_document(Object{{"id", "t"}, {"document", Object{{"root", Object{{"id", "box"}, {"type", "Box"}}}}},
        {"animations", std::move(animations)}, {"stateMachines", std::move(machines)}});
    return std::make_unique<Player>(std::move(own));
}

Value key(double time, Value value) { return Object{{"time", time}, {"value", std::move(value)}}; }
Value fade(Array events = {}) {
    return Object{{"id", "fade"}, {"duration", 1}, {"events", std::move(events)},
        {"tracks", Array{Object{{"target", "box"}, {"property", "style:opacity"}, {"keys", Array{key(0, 0), key(1, 1)}}}}}};
}

template <typename Fn>
std::string error_of(Fn&& fn) {
    try { fn(); } catch (const std::invalid_argument& e) { return e.what(); }
    return {};
}

void direct(const Value& all) {
    const Fixture fixture(all);

    // Listeners may act at once: stop from an event, start from an end.
    const auto p = screen(fixture, Object{{"fade", fade({Object{{"time", 0.5}, {"name", "half"}}, Object{{"time", 0.5}, {"name", "again"}}})}}, {});
    Animator& a = p->motion.animator;
    const auto clip = p->ui.document()->animations->clips.at("fade");
    const auto opacity = [&] { return p->ui.root().style().number("opacity", -1); };
    int events = 0, ends = 0;
    a.play(0, clip, "", {}, [&](int64_t token, Signal signal, const std::string&) {
        if (signal == Signal::kEvent) { events++; a.stop(token); }
        else if (++ends == 1) a.tween(0, "box", {{"opacity", 0}}, 1, {});
        CHECK(signal != Signal::kFinished);
    });
    p->motion.advance(0.5);
    p->ui.resolve_styles();
    CHECK(events == 2 && ends == 1 && a.active() == 1 && opacity() == 0.5);
    p->motion.advance(0.5);
    p->ui.resolve_styles();
    CHECK(opacity() == 0.25);

    // The editor's timeline: a paused playback posed by seeking, then handed back.
    const Animator::Owner timeline = a.new_owner();
    PlayOptions paused;
    paused.speed = 0;
    const int64_t scrub = a.play(timeline, clip, "", paused);
    CHECK(a.active() == 1 && a.seek(scrub, 0.75) && a.elapsed(scrub) == 0.75);
    p->motion.advance(9);
    p->ui.resolve_styles();
    CHECK(opacity() == 0.75 && a.running(scrub) && a.animating());
    a.release_held(timeline);
    p->ui.resolve_styles();
    CHECK(opacity() == -1 && !a.running(scrub) && std::isnan(a.elapsed(scrub)) && a.channels() == 0 && !a.animating());

    // Another owner's animations are left alone, and an owner's values outlive clear().
    a.tween(timeline, "box", {{"opacity", 0.5}}, 0, {});
    a.clear(a.new_owner());
    a.release_held(0);
    a.clear(timeline);
    CHECK(a.channels() == 1);

    TweenOptions add;
    add.add = true;
    CHECK(error_of([&] { a.tween(0, "box", {{"color", 3}}, 1, {}, add); }) == "color: a color delta cannot be Num[value=3.0]");

    // Clocks.
    Clocks& c = p->motion.clocks;
    c.define("battle");
    c.set("battle", 3);
    c.define("battle");
    c.advance("battle", -1);
    CHECK(c.now("battle") == 3);
    CHECK(error_of([&] { c.now("x"); }) == "no clock 'x' (clocks: [ui, game, battle])");
    CHECK(error_of([&] { c.set("ui", 1); }).starts_with("the ui clock") && error_of([&] { c.set("battle", NAN); }) == "clock time must be finite");
    CHECK(error_of([&] { c.define(" "); }) == "clock name must not be blank");

    // Machines whose element or first state is missing do nothing, and say what there is.
    const auto q = screen(fixture, {}, Object{{"m", Object{{"id", "m"}, {"driver", "interaction"}, {"element", "gone"}, {"initial", "nowhere"}}},
        {"n", Object{{"id", "n"}, {"driver", "interaction"}, {"element", "box"}, {"initial", "a"}, {"states", Array{Object{{"name", "a"}}, Object{{"name", "hover"}}}}}}});
    q->motion.advance(0.1);
    q->ui.reload(q->ui.document());
    CHECK(*q->motion.machines.state("", "m") == "nowhere" && *q->motion.machines.state("", "n") == "a" && q->motion.machines.state("x", "m") == nullptr);
    CHECK(error_of([&] { q->motion.machines.set("", "z", "a"); }) == "no state machine 'z' (machines: [m, n])");
    CHECK(q->motion.machines.set("", "n", "a") == 0 && q->ui.diagnostics().empty());

    // Recycling tells which component instances start over.
    Player r(fixture);
    CHECK(r.motion.recycled(r.ui.root()) == std::vector<std::string>{"b1"});

    // What the readers fill in.
    const auto read = read_clip(*all.field("documents")->array()->front().field("animations")->field("spin"));
    CHECK(read->loop == Loop::kLoop && read->tracks.size() == 2 && read->tracks[1].keys[0].easing.bezier.has_value() && read->events.size() == 3);
    const auto machine = read_state_machine(Object{{"id", "m"}, {"transitions", Array{Object{{"to", "a"}}, Object{{"from", "b"}, {"to", "a"}, {"blend", 2}}}}});
    CHECK(!machine->interaction && machine->transition("b", "a")->blend == 2 && machine->transition("c", "a")->from == "*" && machine->transition("a", "b") == nullptr);
}
}  // namespace

int main(int argc, char** argv) {
    std::string path = __FILE__;
    path = path.substr(0, path.find_last_of("/\\") + 1) + "fixtures/ui/anim/trace.bin";
    std::ifstream in(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
    CHECK(!bytes.empty());
    if (bytes.empty()) return 1;
    std::size_t at = 0;
    const Value all = decode({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, at, kDocumentDepth);
    std::ofstream dump;
    if (argc > 1) dump.open(argv[1]);
    replay(all, dump);
    direct(all);

    if (failures == 0) std::puts("ui_anim: ok");
    return failures == 0 ? 0 : 1;
}
