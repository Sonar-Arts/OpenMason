#include "uidoc/game_ui.hpp"

#include "core/embedded.hpp"
#include "core/log.hpp"
#include "json.hpp"

#include <algorithm>

namespace mason::editor::uidoc {

namespace {

const ui::Value& in(const ui::Value& v, std::string_view key) {
    static const ui::Value none;
    const ui::Value* f = v.field(key);
    return f ? *f : none;
}
std::string word(const ui::Value& v, std::string_view key, std::string_view none = {}) {
    const std::string* s = in(v, key).string();
    return s ? *s : std::string(none);
}

ui::Value json_in(const std::string& text, const std::string& name) {
    ui::Findings findings;
    auto out = author::parse_json(text, name, findings);
    if (out) return std::move(*out);
    log_error("UI host: {} is no JSON: {}", name, findings.list.empty() ? "" : findings.list.front().message);
    return {};
}

Widget widget_in(const ui::Value& v) {
    Widget w;
    w.type = word(v, "type");
    if (const double* version = in(v, "version").number()) w.version = static_cast<int>(*version);
    w.accepts_children = in(v, "acceptsChildren").is_true();
    w.measured = in(v, "measured").is_true();
    w.description = word(v, "description");
    w.role = word(v, "role", w.role);
    const auto* properties = in(v, "properties").array();
    for (const ui::Value& p : properties ? *properties : ui::Array{}) {
        WidgetProperty out{word(p, "name"), ui::from_word<ui::ValueType>(word(p, "type")).value_or(ui::ValueType::kString), in(p, "default"),
                           word(p, "description"), {}};
        if (const auto* words = in(p, "keywords").array()) for (const ui::Value& k : *words) if (k.string()) out.keywords.push_back(*k.string());
        std::ranges::sort(out.keywords);
        w.properties.push_back(std::move(out));
    }
    return w;
}

}  // namespace

GameWidgets GameWidgets::of(const Contributions& known) {
    GameWidgets out;
    for (const UiHost* h : known.ui_hosts.all()) {
        if (h->widgets.empty()) continue;
        const ui::Value v = json_in(h->files->read(h->widgets).value_or(""), h->widgets);
        const auto* list = in(v, "widgets").array();
        for (const ui::Value& w : list ? *list : ui::Array{}) {
            out.widgets.push_back(widget_in(w));
            if (in(w, "drawsProvider").is_true()) out.provider_widgets.push_back(out.widgets.back().type);
        }
        const auto* aliases = in(v, "aliases").object();
        for (const auto& [name, type] : aliases ? *aliases : ui::Object{}) if (type.string()) out.aliases.emplace(name, *type.string());
    }
    return out;
}

GameUi::GameUi(const Contributions& known, const GameTargets& targets) : widgets_(GameWidgets::of(known)) {
    const GameTarget* active = targets.active();
    if (active) {
        game_.name = active->name;
        game_.name_space = active->name_space;
        if (active->writable) game_.resources = targets.place(*active).tree;
    }
    for (const TextureContainer* c : known.texture_containers.all()) game_.textures.push_back(*c);

    auto painters = std::make_shared<Painters>();
    for (const UiHost* h : known.ui_hosts.all()) {
        const GameTarget* game = known.targets.find(h->target);
        const auto resource = [&targets, game](std::string_view path) { return targets.read(*game, path.starts_with('/') ? path.substr(1) : path); };
        auto font = h->font.empty() ? std::nullopt : resource(h->font);
        if (!font && !h->font.empty()) log_warning("UI host {}: the game has no {}", h->id, h->font);
        if (!h->looks.empty()) {
            try {
                painters->all.push_back(std::make_shared<Looks>(h->files->read(h->looks).value_or(""), h->looks,
                                                                Looks::Files{resource, game_.textures, font ? typeface_from(*font) : nullptr}));
                if (game == active) painters->own = painters->all.back();
            } catch (const std::exception& e) {
                log_error("UI host {}: {}", h->id, e.what());
            }
        }
        if (game != active) continue;

        const ui::Value v = json_in(h->files->read(h->host).value_or(""), h->host);
        ui::Findings findings;
        ui::RecordReader reader(&v, h->host, &findings);
        game_.host = std::make_shared<const author::Host>(author::read_host(reader));
        for (const ui::Finding& f : findings.list) log_warning("UI host {}: {} {}: {}", h->id, h->host, f.pointer, f.message);
        game_.content = game->ui_content;
        if (!game_.content.empty()) {
            game_.packaged.push_back(author::mounted_source(std::nullopt, game_.content + "/", {extensions_of(game_.textures)},
                                                            [resource](const std::string& path) -> std::optional<author::Bytes> {
                                                                auto bytes = resource(path);
                                                                return bytes ? std::optional(author::Bytes(std::move(*bytes))) : std::nullopt;
                                                            }));
        }
        if (auto fixture = resource(h->fixture)) fixture_ = {std::move(*fixture), h->fixture};
        else log_warning("UI host {}: the game has no {}", h->id, h->fixture);
        if (font) font_ = std::move(*font);
    }
    painters_ = std::move(painters);
    if (font_.empty()) font_ = embedded_file("/fonts/JetBrainsMono-Regular.ttf").value_or("");
    typeface_ = typeface_from(font_);
}

std::optional<StageGame::Fixture> GameUi::fixture(const author::Archive& document) const {
    const bool ours = std::ranges::any_of(document.manifest.host_apis, [&](const author::HostRequirement& h) { return h.id.starts_with(game_.name_space + ":"); });
    return ours ? fixture_ : std::nullopt;
}

std::vector<std::string> GameUi::theme_names(std::string_view property) const {
    const bool surface = property == "-sb-surface";
    if (!surface && property != "-sb-symbol") return {};
    std::vector<std::string> out = surface
        ? std::vector<std::string>{"auto", "none", "button", "button-disabled", "button-hover", "inset", "panel"}
        : std::vector<std::string>{"none", "arrow-down", "arrow-left", "arrow-right", "arrow-up", "check", "chevron-down", "chevron-left", "chevron-right",
                                   "chevron-up", "cross", "gear", "hand-point", "info", "lock", "magnifier", "minus", "pause", "play", "plus", "star", "warning"};
    for (const auto& looks : painters_->all) {
        const auto& more = looks->names(surface ? Looks::Kind::surface : Looks::Kind::symbol);
        out.insert(out.end(), more.begin(), more.end());
    }
    std::ranges::sort(out);
    return out;
}

HostLook GameUi::look() const {
    const auto draw = [painters = painters_](const HostDrawing& d) {
        using Kind = Looks::Kind;
        const Kind kind = d.kind == HostDrawing::Kind::provider ? Kind::provider : d.kind == HostDrawing::Kind::surface ? Kind::surface
            : d.kind == HostDrawing::Kind::symbol ? Kind::symbol : Kind::widget;
        const auto element = [&d](std::string_view what, const std::string& name) -> ui::Value {
            if (what == "prop") return d.element.prop(name);
            if (what == "state") return d.element.has_state(name);
            if (what == "class") return std::ranges::contains(d.element.classes(), name);
            if (what == "provider" && d.draw_provider) d.draw_provider();
            if (what != "custom") return {};
            const auto customs = d.element.style().customs;
            const auto it = customs.find(name);
            return it == customs.end() ? ui::Value() : it->second;
        };
        const Looks::Task task{kind, d.name, {d.rect.x, d.rect.y, d.rect.width, d.rect.height}, d.scale, d.color, d.shadow, element};
        if (kind == Kind::provider) return painters->own && painters->own->paint(d.surface, task);
        return std::ranges::any_of(painters->all, [&](const auto& looks) { return looks->paint(d.surface, task); });
    };
    return {typeface_, widgets_.provider_widgets, draw};
}

const std::shared_ptr<const GameUi>& GameUis::now() {
    if (!now_) {
        now_ = std::make_shared<const GameUi>(known_, targets_);
        now_->publish();
    }
    return now_;
}

}  // namespace mason::editor::uidoc
