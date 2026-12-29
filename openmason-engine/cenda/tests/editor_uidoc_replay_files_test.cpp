// Open UI documents and their files, recorded from the Java editor (*.files, by UiDocServicesFixtureTest; OpenMason #210): new, saved,
// exported, imported, recovered, deployed; how they are looked at, the project's files and images, what is wrong with a document, and sprite
// sheets being edited.

#include "editor_uidoc_project_steps.hpp"
#include "uidoc/diagnostics.hpp"
#include "uidoc/documents.hpp"
#include "uidoc/images.hpp"
#include "uidoc/sheet_draft.hpp"
#include "uidoc/view_state.hpp"

#include <thread>

using namespace mason::editor;
using namespace mason::editor::uidoc;
using namespace mason::editor::uidoc::replay;

namespace {

std::string none(const std::string& s, const char* none = "-") { return s.empty() ? none : s; }
std::string bars(const std::vector<std::string>& all) {
    std::string out = std::to_string(all.size()) + " ";
    for (std::size_t i = 0; i < all.size(); ++i) out += (i == 0 ? "" : " | ") + all[i];
    return out;
}
std::string told(const std::vector<ui::Finding>& all) {
    std::string out = std::to_string(all.size());
    for (const ui::Finding& f : all) {
        const char* severity = f.is_error() ? "ERROR" : f.severity == ui::Finding::Severity::kWarning ? "WARNING" : "INFO";
        out += (&f == all.data() ? " " : " | ") + std::string(severity) + " " + f.code + " " + f.entry + f.pointer + " " + f.message;
    }
    return out;
}
std::string told(const HostCheck& c) { return (c.runnable() ? "runs " : "refused ") + list(c.lines()); }

author::SpriteSheet sheet(const std::string& text) {
    ui::Findings findings;
    auto s = author::read_sprites(text, "test.sprites.json", findings);
    findings.throw_if_errors("Sprite sheet test.sprites.json");
    return s.value();
}

std::string told(const std::optional<author::Bytes>& stamp) {
    if (!stamp) return "nothing";
    std::string out;
    for (const char c : author::write_json(document_value(json(stamp->text())))) {
        if (std::isspace(static_cast<unsigned char>(c)) == 0) out += c;
        else if (!out.ends_with(' ')) out += ' ';
    }
    return out + digest(stamp->text());
}

class Files final : public ProjectSteps {
public:
    Files() { start(); }

private:
    // An editor that starts: what was open is gone, as after a crash.
    void start() {
        docs_.clear();
        views_.clear();
        doc_ = nullptr;
        documents_.emplace(project, beside("recovery"));
        documents_->stamps = [this](const UiDocument& d) { return view_stamps(d, view(d)); };
    }

    // Read from the file when it is first asked for.
    DocumentView& view(const UiDocument& d) {
        if (const auto known = views_.find(&d); known != views_.end()) return known->second;
        for (const UiDocumentPtr& open : documents_->all()) {
            if (open.get() == &d) return views_.emplace(&d, restore_view(*open)).first->second;
        }
        throw std::logic_error("it is not open");
    }

    fs::path file(const std::string& relative) const { return folder / author::path_from(relative); }
    std::string place(const fs::path& p) const { return p.empty() ? "nowhere" : tidy(to_utf8(p)); }
    std::string saved(const std::string& why) const { return why.empty() ? "saved " + place(doc_->path()) : tidy(why); }

    std::string opened(const std::string& name, const Documents::Opened& r) {
        if (!r.document) return tidy(r.error);
        docs_[name] = doc_ = r.document;
        static constexpr const char* kOrigins[] = {"new", "file", "sbui_copy", "recovered"};
        return kOrigins[static_cast<int>(doc_->origin())] + (r.recovery ? " recovery of " + r.recovery->title : std::string());
    }

    // Several may be written in one millisecond, so they go by title.
    Recovery::Slot slot(const std::string& title) {
        const std::vector<Recovery::Slot> all = documents_->recovery().slots();
        return *std::ranges::find(all, title, &Recovery::Slot::title);
    }

    std::optional<std::string> step(const Words& s) override {
        std::optional<std::string> made = files(s);
        if (doc_) doc_->message = tidy(doc_->message);
        return made;
    }

    std::optional<std::string> files(const Words& s) {
        const std::string& what = s[0];
        Documents& open = *documents_;
        const auto titles = [](const std::vector<UiDocumentPtr>& all) {
            std::vector<std::string> out;
            for (const UiDocumentPtr& d : all) out.push_back(d->title());
            return list(out);
        };
        const auto closing = [&] {
            const DocPtr d = docs_.at(s[1]);
            docs_.erase(s[1]);
            views_.erase(d.get());
            return d;
        };

        // Open ones
        if (what == "new") {
            static constexpr std::string_view kNames[] = {"blank_screen", "menu_screen", "blank_component", "button_component"};
            docs_[s[1]] = doc_ = open.create(static_cast<Template>(std::ranges::find(kNames, s[2]) - std::begin(kNames)), s[3], s[4]);
        } else if (what == "openfile") return opened(s[1], open.open(file(s[2])));
        else if (what == "doc") doc_ = docs_.at(s[1]), open.activate(doc_.get());
        else if (what == "close") open.close(closing().get()), doc_ = open.active();
        else if (what == "closekeep") {
            const bool kept = open.close_keeping_recovery(closing());
            doc_ = open.active();
            return truth(kept);
        } else if (what == "tabs") return titles(open.all()) + " " + (open.active() ? open.active()->title() : "-") + " unsaved " + titles(open.unsaved());
        else if (what == "session") start();

        // Saved, exported, imported
        else if (what == "save") return saved(open.save(*doc_));
        else if (what == "saveas") return saved(open.save_as(*doc_, file(s[1])));
        else if (what == "target") return place(open.default_target(*doc_)) + " " + place(open.default_export_target(*doc_));
        else if (what == "stampschanged") return truth(open.stamps_changed(*doc_));
        else if (what == "export") {
            const Documents::Exported r = open.export_to(*doc_, file(s[2]), s[1] == "all");
            return (r.error.empty() ? "written" : tidy(r.error)) + " " + told(r.findings) + (r.check ? " " + told(*r.check) : "");
        } else if (what == "import") return opened(s[1], open.import_into_project(file(s[2]), s.size() > 3 ? file(s[3]) : fs::path{}));
        else if (what == "importtarget") return place(open.import_target(file(s[1])));

        // Recovery
        else if (what == "recover") return truth(open.recovery().write(*doc_));
        else if (what == "tick") open.tick(real(s[1]));
        else if (what == "slots") {
            std::vector<std::string> out;
            for (const Recovery::Slot& slot : open.recovery().slots()) {
                out.push_back(digest(Recovery::read(slot)) + " " + place(slot.file) + " " + slot.document_id + " " + slot.title + (open.recovery().is_own(slot) ? " own" : ""));
            }
            std::ranges::sort(out);
            return bars(out);
        } else if (what == "restore") return truth(open.restore(*doc_, slot(s[1])));
        else if (what == "recovered") return opened(s[1], open.open_recovered(slot(s[2])));
        else if (what == "discard") open.recovery().clear(slot(s[1]));
        else if (what == "wait") std::this_thread::sleep_for(std::chrono::milliseconds(5));  // so that the next copy is the later one
        else if (what == "longago") fs::last_write_time(file(s[1]), fs::file_time_type::clock::now() - std::chrono::hours(1));

        // How it is looked at
        else if (what == "view") look(view(*doc_), s);
        else if (what == "viewed") {
            views_.erase(doc_.get());
            return looked(view(*doc_));
        } else if (what == "stamp") {
            const std::string workspace = told(std::optional(workspace_stamp(*doc_, view(*doc_))));
            return workspace + " " + told(view(*doc_).timeline.stamp(doc_->archive()));
        } else if (what == "resolution") {
            const ResolutionPreset& p = resolution_of(integer(s[1]), integer(s[2]));
            return std::string(p.label) + ", " + std::string(p.note);
        } else if (auto told = project_step(s)) return told->empty() ? std::nullopt : told;
        else if (what == "d") return draft({s.begin() + 1, s.end()});
        else return ProjectSteps::step(s);
        return std::nullopt;
    }

    // "": done, with nothing to say. None: it is another step.
    std::optional<std::string> project_step(const Words& s) {
        const std::string& what = s[0];
        std::vector<std::string> out;
        if (what == "entries") {
            static constexpr const char* kKinds[] = {"screen", "component", "export", "stylesheet", "script", "other"};
            for (const ProjectContext::Entry& e : project.entries(true)) {
                out.push_back(std::string(kKinds[static_cast<int>(e.kind)]) + " " + e.relative + " " + none(e.document_id) + " " + e.label());
            }
            return bars(out);
        }
        if (what == "convention") return place(project.convention_path(s[1]));
        if (what == "relative") return none(project.relative(file(s[1])), "null");
        if (what == "rows") {
            for (const author::Dependency& r : project.component_rows(s[1])) {
                out.push_back(r.id + " " + std::string(ui::word(r.kind)) + " " + std::string(ui::word(r.mode)) + " " + r.sha256.substr(0, 8) + " " + std::to_string(r.size) + " " +
                              r.source_hint.value_or("null") + " " + ui::bracketed(r.requires_ids));
            }
            return bars(out);
        }
        if (what == "images") {
            for (const ProjectImage& p : project_images(project)) out.push_back(std::string(ui::word(p.kind)) + " " + p.relative + " " + p.id);
            return bars(out);
        }
        if (what == "choices") {
            for (const ImageChoice& c : image_choices(doc_->archive(), project.sources())) {
                out.push_back(c.ref + " " + c.group + " " + c.label + " " + std::string(ui::word(c.kind)) + (c.skin ? " skin" : ""));
            }
            return bars(out);
        }
        if (what == "editable") {
            const EditableTexture t = editable_texture(doc_->archive(), some(s[1]), project);
            return none(t.texture) + " " + place(t.file) + (t.container ? " container" : "") + (t.problem.empty() ? "" : " " + t.problem);
        }
        if (what == "addimage" || what == "addsheet" || what == "newsheet" || what == "savesheet") {
            try {
                doc_->execute(image_command(s));
            } catch (const std::runtime_error& e) {
                return tidy(e.what());
            }
            return "";
        }
        if (what == "diagnostics") {
            static constexpr const char* kSeverities[] = {"error", "warning", "info"};
            static constexpr const char* kSources[] = {"format", "assets", "runtime", "references", "script", "preview"};
            for (const Trouble& t : diagnostics_.of(doc_->shared_archive(), nullptr)) {
                out.push_back(std::string(kSeverities[static_cast<int>(t.severity)]) + " " + kSources[static_cast<int>(t.source)] + " " + none(t.element) + " " + t.message + " (" + t.detail +
                              ") " + std::to_string(t.line) + " " + none(t.script));
            }
            return bars(out);
        }
        if (what == "game") {
            if (s[1] == "-") return game = nullptr, "";
            ui::Findings findings;
            const std::string host = s[1].substr(0, s[1].find('.')) + ".host.json";  // the fixture's host as Java describes it
            const ui::Value v = author::parse_json(bytes_of(fixture(host)), host, findings).value();
            ui::RecordReader r(&v, host, &findings);
            demo_.host = std::make_shared<const author::Host>(author::read_host(r));
            demo_.content = "ui";
            CHECK(findings.list.empty());
            return game = &demo_, "";
        }
        if (what == "deploy") {
            try {
                plan_ = documents_->plan_deploy(*doc_, s[1] == "all", folder / "Game");
            } catch (const ui::FormatError& e) {
                return reason(e);
            } catch (const std::runtime_error& e) {
                return tidy(e.what());
            }
            for (const Deploy::File& f : plan_.files) out.push_back(place(f.target) + ":" + digest(f.bytes.text()) + (f.conflict ? "!" : ""));
            return plan_.screen + " " + list(out) + " " + list(plan_.notes) + " " + told(plan_.check);
        }
        if (what == "deployed") {
            try {
                for (const fs::path& f : write_deploy(plan_, on(s[1]))) out.push_back(place(f));
                return list(out);
            } catch (const std::runtime_error& e) {
                return tidy(e.what());
            }
        }
        return std::nullopt;
    }

    uidoc::Command image_command(const Words& s) const {
        if (s[0] == "newsheet") return new_sheet(doc_->archive(), project, s[1]);
        if (s[0] == "savesheet") return save_sheet(s[1], sheet(s[2]), project);
        const std::vector<ProjectImage> all = project_images(project);
        const ProjectImage& image = *std::ranges::find(all, s[1], &ProjectImage::relative);
        return s[0] == "addimage" ? add_image(project, image) : add_sheet(project, image);
    }

    static void look(DocumentView& v, const Words& s) {
        for (const Words& part : parts(s, 1)) {
            const auto n = [&](std::size_t i) { return real32(part[i]); };
            if (part[0] == "at") v.transform.set(n(1), n(2), n(3));
            else if (part[0] == "frame") v.frame_width = integer(part[1]), v.frame_height = integer(part[2]);
            else if (part[0] == "scale") v.ui_scale = n(1), v.pixel_ratio = n(2);
            else if (part[0] == "hide") v.hidden.insert(part[1]);
            else if (part[0] == "lock") v.locked.insert(part[1]);
            else if (part[0] == "clip") v.timeline.active_clip = some(part[1]), v.timeline.clip(part[1]) = {n(2), n(3)};
            else if (part[0] == "snap") v.timeline.snap_fps = n(1);
            else throw std::logic_error("what is " + part[0]);
        }
    }

    static std::string looked(DocumentView& v) {
        const auto n = [](float f) { return " " + ui::java_text(f); };
        const TimelineView::Clip open = v.timeline.clip("open");
        return "frame " + std::to_string(v.frame_width) + " " + std::to_string(v.frame_height) + " scale" + n(v.ui_scale) + n(v.pixel_ratio) + n(v.scale()) + " at" + n(v.transform.zoom()) +
               n(v.transform.pan_x()) + n(v.transform.pan_y()) + (v.fit_pending ? " fit" : "") + (v.auto_fit ? " auto" : "") + " hidden " + list(v.hidden) + " locked " + list(v.locked) +
               " clip " + none(v.timeline.active_clip) + " snap" + n(v.timeline.snap_fps) + " open" + n(open.zoom) + n(open.scroll);
    }

    // --- A sprite sheet being edited ---

    std::string draft(const Words& s) {
        const std::string& what = s[0];
        std::string made;
        if (what == "open") draft_.emplace("demo:sheet", sheet(s[1]));
        else if (what == "reload") draft_->reload(sheet(s[1]));
        else if (what == "applied") draft_->mark_applied();
        else if (what == "select") draft_->select(some(s[1]));
        else if (what == "end") draft_->end_interaction();
        else if (what == "undo") draft_->undo();
        else if (what == "redo") draft_->redo();
        else if (what == "add") made = draft_->add_sprite(integer(s[1]), integer(s[2]), integer(s[3]), integer(s[4]), some(s[5]));
        else if (what == "set") {
            draft_->set_sprite(s[1], sheet(R"({"format":"omui-sprites","version":1,"texture":"a:b","width":64,"height":64,"sprites":[)" + s[2] + "]}").sprites.at(0), some(s[3]));
        } else if (what == "rename") made = truth(draft_->rename(s[1], s[2]));
        else if (what == "duplicate") draft_->duplicate(s[1]);
        else if (what == "remove") draft_->remove(s[1]);
        else if (what == "addskin") made = draft_->add_skin(s[1]);
        else if (what == "setskin") {
            const Value v = json(s[2]);
            SheetDraft::Skin skin;
            skin.name = v["name"].as_string();
            for (const std::string_view state : kSkinStates) {
                if (v.find(state)) set_skin_region(skin, state, v[state].as_string());
            }
            draft_->set_skin(s[1], skin, some(s[3]));
        } else if (what == "size") draft_->accept_texture_size(integer(s[1]), integer(s[2]));
        else if (what == "fresh") made = draft_->fresh_name(s[1]);
        else if (what == "check") {
            const author::SheetCheck c = draft_->check(integer(s[1]), integer(s[2]));
            made = list(c.regions) + " " + list(c.slices);
        } else throw std::logic_error("what is " + what);

        const author::SpriteSheet& now = draft_->sheet();
        std::vector<std::string> sprites, skins;
        for (const auto& p : now.sprites) sprites.push_back(p.name + "@" + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.w) + "," + std::to_string(p.h));
        for (const auto& k : now.skins) skins.push_back(k.name + "=" + k.normal + "/" + k.hover.value_or("null"));
        return digest(author::write_json(author::write_sprites(now))) + (draft_->dirty() ? "*" : "") + (draft_->can_undo() ? "u" : "") + (draft_->can_redo() ? "r" : "") + ". " +
               none(draft_->selected(), "null") + " " + list(sprites) + " " + list(skins) + (made.empty() ? "" : " : " + made);
    }

    std::optional<Documents> documents_;
    std::map<const UiDocument*, DocumentView> views_;
    Diagnostics diagnostics_{project};
    Game demo_;
    Deploy plan_;
    std::optional<SheetDraft> draft_;
};

}  // namespace

int main() {
    replay_all(".files", [] { return std::make_unique<Files>(); });
    return failures == 0 ? 0 : 1;
}
