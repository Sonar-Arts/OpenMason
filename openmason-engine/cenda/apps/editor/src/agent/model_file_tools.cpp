// Models as files: new, open, save, import, and a sprite made into one. What is opened comes beside what is there, so that nothing unsaved is
// ever in its way and nobody has to be asked, as the Java editor had to; timeout_seconds is left over from that.
#include "agent/args.hpp"
#include "agent/json_text.hpp"
#include "agent/model_desk.hpp"
#include "agent/model_parts.hpp"
#include "agent/services.hpp"
#include "asset/sprite_meshes.hpp"
#include "model/model_asset.hpp"
#include "model/model_import.hpp"
#include "paint/texture_document.hpp"

#include <algorithm>
#include <cstring>

namespace mason::editor::agent {

namespace {

using cenda::omformat::RgbaImage;
constexpr std::string_view kTextureEditor = "texture_editor";

ImportOptions import_options(const Value& args) {
    ImportOptions o;
    if (const auto scale = number_of(args, "unit_scale")) {
        o.unit_scale = static_cast<float>(*scale);
        if (!(o.unit_scale > 0)) throw Refusal("unit_scale must be > 0");
    }
    o.openmason_axes = !flag_or(args, "keep_axis", false);
    o.merge_quads = flag_or(args, "merge_quads", true);
    o.part_per_node = flag_or(args, "split_parts", true);
    o.animations = flag_or(args, "animations", true);
    o.shape_keys = flag_or(args, "morphs", true);
    o.vertex_groups = flag_or(args, "vertex_groups", true);
    o.max_texture = std::max(0, int_or(args, "max_texture_size", 0));
    return o;
}

// "3 parts, 120 faces, 2 materials, 1 clip"
std::string counted(const Imported& m) {
    std::string out;
    const auto add = [&](int n, const std::string& word, bool always = false) {
        if (n > 0 || always) out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + word + (n == 1 ? "" : "s");
    };
    add(m.parts, "part", true), add(m.faces, "face", true), add(m.materials, "material", true);
    add(m.bones, "bone"), add(m.shape_keys, "morph"), add(m.vertex_groups, "vertex group"), add(static_cast<int>(m.clips.size()), "clip");
    return out;
}

class ModelFiles {
public:
    explicit ModelFiles(const Services& s) : main_(s.main), files_(s.files), desk_(s.models), painted_(s.painted) {}

    Reply save(const Value& args) const {
        const auto path = text_of(args, "file_path");
        const bool prompt = flag_or(args, "prompt", false), overwrite = flag_or(args, "overwrite", false);
        struct Front {
            std::shared_ptr<MeshDocument> model;
            fs::path file;
            std::string name;
        };
        const Front front = main_.run([&] {
            const auto d = need_model(desk_);
            return Front{d, d->path(), d->file().name.empty() ? "model" : d->file().name};
        });
        std::string error;
        const auto wrote = [&](SaveResult r) {
            if (r != SaveResult::saved) throw std::runtime_error(error.empty() ? "the model could not be written" : error);
            desk_->saved(*front.model);
            return true;
        };
        if (!path && !prompt && !front.file.empty()) return files_.save_in_place(front.file, [&](const fs::path&) { return wrote(front.model->save(true, &error)); }).value();
        const WriteRequest request{.kind = core_write_kind("omo"), .path = path, .prompt = prompt, .overwrite = overwrite, .name = front.name, .details = {"Model: " + front.name}};
        return files_.save(request, [&](const fs::path& file) { return wrote(front.model->save_as(file, &error)); }).value();
    }

    Reply open(const Value& args) const { return open_file(need_text(args, "file_path")); }

    Reply create() const {
        return main_.run([&]() -> Reply {
            if (!desk_) throw Refusal("Editor not initialized");
            desk_->create();
            const auto d = desk_->model();
            return Fields().add("opened", d != nullptr).unless_empty("name", d ? d->file().name : "");
        });
    }

    Reply import_file(const Value& args) const {
        const std::string path = need_text(args, "path");
        const ImportOptions options = import_options(args);
        const auto clips = text_of(args, "save_clips_to");
        const fs::path source = files_.sandbox().existing(path);
        const std::string file = to_utf8(source.filename());
        if (!std::ranges::contains(std::array<std::string, 3>{".gltf", ".glb", ".obj"}, lower(to_utf8(source.extension())))) {
            throw Refusal("unsupported_format: " + file + " (import reads .gltf, .glb and .obj)");
        }
        const fs::path folder = clips ? clip_folder(*clips) : fs::path();
        Imported model;
        try {
            model = import_model(source, options);
        } catch (const std::exception& e) {
            throw Refusal("import_failed: import " + file + " failed: " + e.what());
        }
        std::string error;
        const bool opened = main_.run([&] { return desk_ && desk_->create(model.name, model.omo, &error); });
        std::vector<fs::path> saved;
        if (opened && !folder.empty() && !model.clips.empty()) {
            try {
                saved = write_clips(model, folder);
            } catch (const std::exception& e) {
                model.warnings.push_back(std::string("Animation clips not saved: ") + e.what());
            }
        }
        const std::size_t warnings = model.warnings.size();
        const std::string message = !opened ? "Import failed: " + error
                                            : "Imported " + file + " (" + counted(model) + ")" + (warnings ? ", " + std::to_string(warnings) + " warning(s)" : "") +
                                                  (saved.empty() ? "" : ", " + std::to_string(saved.size()) + " clip(s) saved") + " - use Save As to keep it";
        return imported(model, opened, message, saved);
    }

    Reply sprite(const Value& args) const {
        const std::string source = need_text(args, "source");
        const auto output = text_of(args, "output");
        asset::SpriteLayout layout;
        layout.cell = static_cast<float>(number_of(args, "pixel_size").value_or(layout.cell));
        layout.depth = static_cast<float>(number_of(args, "depth").value_or(layout.depth));
        layout.visible = int_or(args, "alpha_threshold", layout.visible);
        layout.merged = flag_or(args, "merge", true);
        const auto [picture, name] = sprite_of(source);
        const asset::SpriteMesh mesh = asset::sprite_mesh(picture, name, layout);

        constexpr std::array<const char*, 6> sides{"front", "back", "right", "left", "top", "bottom"};
        Object by_side;
        for (std::size_t i = 0; i < sides.size(); ++i) by_side.emplace_back(sides[i], mesh.sides[i]);
        Fields out;
        out.add("width", picture.width).add("height", picture.height).add("opaque_pixels", mesh.opaque).add("quads", mesh.quads);
        out.add("triangles", mesh.triangles).add("vertices", mesh.vertices).add("quads_by_direction", std::move(by_side));
        out.add("bounds", Object{{"min", exact(mesh.low)}, {"max", exact(mesh.high)}});
        if (flag_or(args, "dry_run", false)) return out.add("dry_run", true);
        if (!output) throw Refusal("output is required (or dry_run: true)");
        if (mesh.omo.empty()) throw Refusal("empty_sprite: no pixel reaches alpha_threshold " + std::to_string(layout.visible));
        const WriteRequest request{.kind = core_write_kind("omo"), .path = output, .overwrite = flag_or(args, "overwrite", false), .name = name,
                                   .details = {"Sprite mesh of " + name + ": " + std::to_string(mesh.quads) + " quads"}};
        const WriteOutcome saved = files_.save(request, [&](const fs::path& file) {
            std::string error;
            if (!write_file(file, mesh.omo, &error)) throw std::runtime_error(error);
            return true;
        });
        out.add("save", saved.value());
        if (!saved.ok) return out;
        out.add("output", saved.path);
        if (flag_or(args, "open", false)) out.add("open", open_file(saved.path));
        return out;
    }

private:
    Value open_file(const std::string& spelled) const {
        // Spelled as for a save, and only from where agents may write.
        const fs::path file = files_.sandbox().resolve(core_write_kind("omo"), spelled).path;
        std::error_code e;
        if (!fs::is_regular_file(file, e)) throw Refusal("no_such_file: " + to_utf8(file));
        return main_.run([&]() -> Value {
            std::string error;
            const bool opened = desk_ && desk_->open(file, &error);
            Fields out;
            out.add("opened", opened).add("path", to_utf8(file));
            if (const auto d = opened ? desk_->model() : nullptr) out.add("name", d->file().name);
            else out.add("reason", "load_failed").add("message", "the model did not load — see the Open Mason log");
            return out;
        });
    }

    // "project" is its Animations.
    fs::path clip_folder(const std::string& given) const {
        std::string folder = stripped(given);
        if (lower(folder) == "project") folder = "project:Animations";
        folder.erase(folder.find_last_not_of("/\\") + 1);
        return files_.sandbox().resolve(core_write_kind("omanim"), folder + "/probe.omanim").path.parent_path();
    }

    static Value imported(const Imported& m, bool opened, const std::string& message, const std::vector<fs::path>& saved) {
        Fields out;
        out.add("opened", opened).add("message", message);
        out.add("counts", Object{{"parts", m.parts}, {"bones", m.bones}, {"faces", m.faces}, {"triangles", m.triangles}, {"vertices", m.vertices}, {"materials", m.materials},
                                 {"max_influences", m.max_influences}, {"morphs", m.shape_keys}, {"vertex_groups", m.vertex_groups}, {"clips", static_cast<int>(m.clips.size())}});
        out.add("warnings", Array(m.warnings.begin(), m.warnings.end()));
        Array names, files;
        for (const auto& c : m.clips) names.push_back(c.name);
        for (const fs::path& p : saved) files.push_back(to_utf8(p));
        if (!names.empty()) out.add("clips", std::move(names));
        if (!files.empty()) out.add("saved_clips", std::move(files));
        return out;
    }

    std::pair<RgbaImage, std::string> sprite_of(const std::string& source) const {
        if (stripped(source) == kTextureEditor) {
            const auto shown = main_.run([&] { return painted_ ? painted_() : nullptr; });
            if (!shown) throw Refusal("No texture is open in the texture editor — tex_open_editor (face_id, or width+height) or tex_load_project first");
            RgbaImage out{shown->width(), shown->height(), {}};
            out.pixels.resize(shown->all().size() * 4);
            std::memcpy(out.pixels.data(), shown->all().data(), out.pixels.size());
            return {std::move(out), "sprite"};
        }
        const fs::path file = files_.sandbox().existing(source);
        const std::string ending = lower(to_utf8(file.extension())), name = to_utf8(file.stem());
        if (ending != ".png" && ending != ".omt") throw Refusal("unsupported_format: " + to_utf8(file.filename()) + " (sprite_mesh reads .png and .omt)");
        const auto bytes = read_file(file);
        if (!bytes) throw Refusal("read_failed: " + to_utf8(file) + ": it cannot be read");
        RgbaImage out;
        if (ending == ".png") {
            if (!cenda::omformat::decode_image(std::as_bytes(std::span(*bytes)), out)) throw Refusal("unreadable_png: " + to_utf8(file));
        } else {
            try {
                (void)cenda::omformat::omo::omt::read(std::as_bytes(std::span(*bytes)));  // says why it cannot
            } catch (const std::exception& e) {
                throw Refusal("read_failed: " + to_utf8(file) + ": invalid .omt: " + e.what());
            }
            out = load_texture(*bytes);
            if (out.pixels.empty()) throw Refusal("empty_texture: " + to_utf8(file) + " has no visible layer");
        }
        return {std::move(out), name};
    }

    MainThread& main_;
    FileWriter& files_;
    ModelDesk* desk_;
    std::function<std::shared_ptr<const paint::Pixels>()> painted_;
};

}  // namespace

ToolGroup model_file_tools(const Services& s) {
    ToolGroup g = contract_group("core.model-files");
    const ModelFiles m(s);
    g.handle("model_save", [m](const Value& a) { return m.save(a); });
    g.handle("model_open", [m](const Value& a) { return m.open(a); });
    g.handle("model_import", [m](const Value& a) { return m.import_file(a); });
    g.handle("sprite_mesh", [m](const Value& a) { return m.sprite(a); });
    g.handle("model_new", [m](const Value&) { return m.create(); });
    return g;
}

}  // namespace mason::editor::agent
