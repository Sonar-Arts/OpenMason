#include "agent/ui_access.hpp"
#include "uidoc/diagnostics.hpp"
#include "uidoc/inspector.hpp"
#include "vocabulary.hpp"

namespace mason::editor::agent {

using uidoc::UiDocument;
using uidoc::UiDocumentPtr;

namespace {

constexpr std::pair<uidoc::Template, std::string_view> kTemplates[] = {{uidoc::Template::blank_screen, "blank_screen"}, {uidoc::Template::menu_screen, "menu_screen"},
                                                                       {uidoc::Template::blank_component, "blank_component"}, {uidoc::Template::button_component, "button_component"}};

std::string trimmed(std::string_view s) {
    const auto from = s.find_first_not_of(" \t\r\n"), to = s.find_last_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string() : std::string(s.substr(from, to - from + 1));
}

uidoc::Template template_named(const std::optional<std::string>& given) {
    if (!given) return uidoc::Template::blank_screen;
    std::string key = lower(trimmed(*given));
    for (char& c : key) {
        if (c == '-' || c == ' ') c = '_';
    }
    std::vector<std::string> known;
    for (const auto& [id, name] : kTemplates) {
        if (name == key) return id;
        known.emplace_back(name);
    }
    throw Refusal("Unknown template '" + *given + "'; templates: " + mason::ui::bracketed(known));
}

Refusal taught(int op, const std::string& message, const std::string& hint) {
    const std::string where = op >= 0 && !message.starts_with("op ") ? "op " + std::to_string(op) + ": " : "";
    return Refusal(where + message + (hint.empty() ? "" : " — " + hint) + " (nothing was applied)");
}

// A list of ops, a whole batch, or either as text.
uidoc::OpBatch batch_of(const Value& ops, const std::optional<std::string>& label) {
    if (ops.is_null()) throw Refusal("ops is required: [{\"op\":\"create\",\"type\":\"Label\",...}]");
    Value batch = ops;
    if (const std::string* const text = ops.string(); text && !trimmed(*text).empty()) {
        std::string error;
        auto read = parse_json(*text, &error);
        if (!read) throw Refusal("Op batch is not valid JSON: " + error);
        batch = std::move(*read);
    }
    if (label && batch.array()) batch = Object{{"label", *label}, {"ops", std::move(batch)}};
    else if (label && batch.object()) batch.set("label", *label);
    try {
        return uidoc::OpBatch::parse(batch);
    } catch (const uidoc::BadOps& e) {
        throw taught(e.op, e.what(), e.hint);
    }
}

class Ui {
public:
    explicit Ui(const Services& s) : ui_(s) {}

    // --- Documents ---
    Reply documents() const {
        return ui_.main.run([&]() -> Reply {
            Array out;
            for (const UiDocumentPtr& d : ui_.documents().all()) out.push_back(ui_.about(*d));
            return out;
        });
    }

    Reply create(const Value& args) const {
        const auto of = text_of(args, "template"), name = text_of(args, "name");
        const std::string id = need_text(args, "id");
        return ui_.main.run([&]() -> Reply {
            const uidoc::Template t = template_named(of);
            uidoc::Documents& open = ui_.documents();
            if (!mason::ui::author::is_logical_id(id)) {
                throw Refusal("id '" + id + "' is not a document id; ids look like namespace:path, lowercase (" + open.project().game().name_space + ":ui/screens/main_menu)");
            }
            for (const UiDocumentPtr& d : open.all()) {
                if (d->id() == id) throw Refusal("A document with id " + id + " is already open (" + d->title() + "); pick another id or ui_close it");
            }
            const UiDocumentPtr made = open.create(t, id, name ? trimmed(*name) : id.substr(id.rfind('/') + 1));  // npos + 1 is 0
            ui_.desk().show();
            return ui_.about(*made);
        });
    }

    Reply open(const Value& args) const {
        const fs::path file = ui_.files.sandbox().existing(need_text(args, "path"));
        return ui_.main.run([&]() -> Reply {
            const uidoc::Documents::Opened o = ui_.desk().open(file);
            if (!o.document) throw Refusal(o.error);
            ui_.desk().show();
            return ui_.about(*o.document);
        });
    }

    Reply close(const Value& args) const {
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            const std::string title = d->title(), id = d->id();
            const bool unsaved = ui_.desk().unsaved(*d);
            if (unsaved && !flag_or(args, "discard", false)) {
                throw Refusal("'" + title + "' has unsaved changes: ui_save it first, or pass discard:true to close it (the changes stay in crash recovery for the author)");
            }
            if (unsaved) {
                ui_.desk().settle(*d);
                if (!ui_.documents().close_keeping_recovery(d)) {
                    throw Refusal("'" + title + "' was not closed: its unsaved changes could not be kept in crash recovery (see the log); save or close it in the editor");
                }
            } else {
                ui_.documents().close(d.get());
            }
            Fields out;
            out.add("ok", true).add("closed", id).add("open", static_cast<std::int64_t>(ui_.documents().all().size()));
            if (unsaved) out.add("recovery", "the unsaved changes were kept in crash recovery; the author can restore them by reopening the document");
            return out;
        });
    }

    Reply activate(const Value& args) const {
        need_text(args, "doc");
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            ui_.documents().activate(d.get());
            ui_.desk().show();
            return ui_.about(*d);
        });
    }

    // --- Reading ---
    Reply tree(const Value& args) const {
        const bool internals = flag_or(args, "internals", false);
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply { return tree(*d, internals); });
    }

    Reply get(const Value& args) const {
        const std::string key = need_text(args, "key");
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            return uidoc::inspect_element(d->archive(), ui_.laid_out(*d, false), key, flag_or(args, "computed", false));
        });
    }

    Reply diagnostics(const Value& args) const {
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply { return diagnostics(*d); });
    }

    Reply style_sheets(const Value& args) const {
        const std::string key = text_of(args, "key").value_or("");
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            return uidoc::inspect_sheets(d->archive(), key.empty() ? nullptr : ui_.laid_out(*d, true), key);
        });
    }

    Reply sprite_sheets(const Value& args) const {
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            const uidoc::ProjectContext& project = ui_.documents().project();
            return uidoc::inspect_sprites(d->archive(), project.sources(), project.game().textures);
        });
    }

    // --- Editing ---
    // One step, or none at all.
    Reply ops(const Value& args) const {
        const uidoc::OpBatch batch = batch_of(args["ops"], text_of(args, "label"));
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            ui_.desk().settle(*d);
            d->end_interaction();  // no part of what somebody drags or types there
            const std::uint64_t before = d->revision();
            const bool done = d->execute(batch.command(sources()));
            d->end_interaction();
            if (!done) {
                if (const auto& f = batch.failure()) {
                    throw taught(f->op, "op " + std::to_string(f->op) + " (" + f->name + ") failed: " + f->message + ". The document is unchanged.", {});
                }
                throw taught(-1, d->message + ". The document is unchanged.", {});
            }
            const bool changed = d->revision() != before;
            Fields out;
            out.add("ok", true).add("ops", static_cast<std::int64_t>(batch.size())).add("changed", changed);
            if (changed) out.add("step", d->history().undo_label());
            if (!batch.aliases().empty()) {
                Object bound;
                for (const auto& [name, keys] : batch.aliases()) bound.emplace_back(name, texts_value(keys));
                out.add("bound", std::move(bound));
            }
            out.add("selection", texts_value(d->selection())).add("dirty", ui_.desk().unsaved(*d));
            if (flag_or(args, "verbose", false)) out.add("tree", tree(*d, false));
            return out;
        });
    }

    Reply undo(const Value& args, bool redo) const {
        return with_document(args, [&](const UiDocumentPtr& d) -> Reply {
            History& h = d->history();
            const std::string label = redo ? h.redo_label() : h.undo_label();
            if (!(redo ? h.can_redo() : h.can_undo())) throw Refusal(std::string("Nothing to ") + (redo ? "redo" : "undo") + " in '" + d->title() + "'");
            if (!(redo ? h.redo() : h.undo())) throw Refusal(d->message);
            return Fields().add(redo ? "redone" : "undone", label).add("dirty", ui_.desk().unsaved(*d)).unless_empty("undo", h.undo_label()).unless_empty("redo", h.redo_label());
        });
    }

private:
    template <typename F>
    Reply with_document(const Value& args, F&& what) const {
        const std::string ref = text_of(args, "doc").value_or("");
        return ui_.main.run([&]() -> Reply { return what(ui_.document(ref)); });
    }

    Value tree(UiDocument& d, bool internals) const { return uidoc::inspect_tree(d.archive(), internals ? ui_.laid_out(d, false) : nullptr, internals); }

    Value diagnostics(UiDocument& d) const {
        uidoc::Screen* const screen = ui_.laid_out(d, false);
        const uidoc::Stage& stage = ui_.desk().stage(d);
        Array rows;
        const auto add = [&](std::string_view severity, std::string_view source, const std::string& element, const std::string& message, const std::string& detail) {
            rows.push_back(Fields().add("severity", severity).add("source", source).unless_empty("element", element).add("message", message).unless_empty("detail", detail));
        };
        if (!stage.error().empty()) add("error", "runtime", "", "The document cannot run: " + stage.error(), "");
        std::optional<uidoc::Running> running;
        if (screen) running = {screen->serial(), screen->diagnostics(), [screen](const std::string& key) { return static_cast<bool>(screen->find(key)); }};
        static constexpr std::string_view kSeverities[] = {"error", "warning", "info"}, kSources[] = {"format", "assets", "runtime", "references", "script", "preview"};
        uidoc::Diagnostics all(ui_.documents().project());  // has a name: what of() gives lies in it
        for (const uidoc::Trouble& t : all.of(d.shared_archive(), running ? &*running : nullptr)) {
            add(kSeverities[static_cast<std::size_t>(t.severity)], kSources[static_cast<std::size_t>(t.source)], t.element, t.message,
                t.line > 0 ? t.script + ":" + std::to_string(t.line) : t.detail);
        }
        for (const mason::ui::Finding& f : stage.activation()) {
            add(f.is_error() ? "error" : f.severity == mason::ui::Finding::Severity::kInfo ? "info" : "warning", "preview", "", f.message, f.entry);
        }
        return Object{{"count", static_cast<std::int64_t>(rows.size())}, {"findings", std::move(rows)}};
    }

    uidoc::OpSources sources() const {
        uidoc::ProjectContext& project = ui_.documents().project();
        const auto rows = [&project](const std::string& id) {
            try {
                return project.component_rows(id);
            } catch (const std::exception& e) {
                throw uidoc::Refused("Cannot use component " + id + ": " + uidoc::reason(e));
            }
        };
        return {rows, [&project](const std::string& id) { return project.component_archive(id); }, &project};
    }

    UiAccess ui_;
};

}  // namespace

ToolGroup ui_tools(const Services& s) {
    ToolGroup g = contract_group("ui");
    const Ui u(s);
    const UiPreview preview{UiAccess(s)};
    const UiFiles files{UiAccess(s)};
    g.handle("ui_documents", [u](const Value&) { return u.documents(); });
    g.handle("ui_new", [u](const Value& a) { return u.create(a); });
    g.handle("ui_open", [u](const Value& a) { return u.open(a); });
    g.handle("ui_close", [u](const Value& a) { return u.close(a); });
    g.handle("ui_activate", [u](const Value& a) { return u.activate(a); });
    g.handle("ui_tree", [u](const Value& a) { return u.tree(a); });
    g.handle("ui_get", [u](const Value& a) { return u.get(a); });
    g.handle("ui_diagnostics", [u](const Value& a) { return u.diagnostics(a); });
    g.handle("ui_style_sheets", [u](const Value& a) { return u.style_sheets(a); });
    g.handle("ui_sprite_sheets", [u](const Value& a) { return u.sprite_sheets(a); });
    g.handle("ui_ops", [u](const Value& a) { return u.ops(a); });
    g.handle("ui_undo", [u](const Value& a) { return u.undo(a, false); });
    g.handle("ui_redo", [u](const Value& a) { return u.undo(a, true); });
    g.handle("ui_preview", [preview](const Value& a) { return preview.set(a); });
    g.handle("ui_capture", [preview](const Value& a) { return preview.capture(a); });
    g.handle("ui_preview_input", [preview](const Value& a) { return preview.input(a); });
    g.handle("ui_console", [preview](const Value& a) { return preview.console(a); });
    g.handle("ui_save", [files](const Value& a) { return files.save(a); });
    g.handle("ui_save_as", [files](const Value& a) { return files.save_as(a); });
    g.handle("ui_export", [files](const Value& a) { return files.export_document(a); });
    g.handle("ui_import_sbui", [files](const Value& a) { return files.import_sbui(a); });
    return g;
}

}  // namespace mason::editor::agent
