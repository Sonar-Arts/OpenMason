// The Texture Editor for the tools of agents, without a window: what app/agent/texture_desk.cpp and app/face_editing.cpp do together.
#pragma once

#include "editor_agent_test.hpp"

#include "agent/args.hpp"
#include "agent/texture_desk.hpp"
#include "model/face_texture.hpp"

namespace agent_test {

class HeadlessTextures final : public TextureDesk {
public:
    DocumentSet open_ones;
    paint::Painter hand;
    paint::Palettes swatches;
    std::vector<PaintedFace> faces;
    bool visible = false, painting = false;
    int models_saved = 0, untitled = 1;

    DocumentSet& documents() override { return open_ones; }
    bool shown() override { return visible; }
    bool busy() override { return painting || hand.painting(); }
    void settle() override { hand.settle(); }

    void create(int width, int height) override { add(std::make_shared<paint::TextureDocument>("Untitled-" + std::to_string(untitled++), width, height)); }
    bool open(const fs::path& omt, std::string* error) override {
        if (const Document* const there = open_ones.find(omt)) {
            open_ones.activate(there);
            return show(), true;
        }
        try {
            add(std::make_shared<paint::TextureDocument>(omt));
        } catch (const std::exception& e) {
            if (error) *error = e.what();
            return false;
        }
        return true;
    }
    void open_face(const std::shared_ptr<MeshDocument>& model, int face) override {
        const auto there = std::ranges::find_if(faces, [&](const PaintedFace& f) { return f.model() == model && f.face() == face; });
        if (there != faces.end()) {
            open_ones.activate(there->texture().get());
            return show();
        }
        auto texture = edit_face_texture(*model, face);
        faces.emplace_back(model, face, texture);
        add(std::move(texture));
    }
    void show() override {
        visible = true;
        hand.show(static_cast<paint::TextureDocument*>(open_ones.active()));
    }
    void close(const Texture& texture) override {
        settle();
        if (texture->face()) flush(), ++models_saved, std::erase_if(faces, [&](const PaintedFace& f) { return f.texture() == texture; });
        hand.show(nullptr);
        open_ones.close(texture.get());
        hand.show(static_cast<paint::TextureDocument*>(open_ones.active()));
    }
    void saved(const Texture&) override {}

    void flush() override {
        for (PaintedFace& f : faces) f.follow(false);
    }
    void resize_face(const Texture& texture, int width, int height) override {
        for (PaintedFace& f : faces) {
            if (f.texture() == texture) f.resize(width, height);
        }
    }

    paint::Painter& painter() override { return hand; }
    void take_color(paint::Color c) override { hand.color = c; }
    const paint::Palettes& palettes() override { return swatches; }
    void set_palettes(paint::Palettes p) override { swatches = std::move(p); }

private:
    void add(Texture texture) {
        hand.settle();
        open_ones.add(std::move(texture));
        show();
    }
};

// What other groups do in the recordings of these.
inline void add_neighbours(ToolBox& box, Headless& h, HeadlessTextures& textures) {
    ToolGroup projects = contract_group("core.projects"), meta = contract_group("core.meta");
    projects.handle("project_create", [&h](const Value& args) -> Reply {
        h.main.run([&] { h.models.create("New Model", blank_model("New Model"), nullptr); });
        const std::string name = args["name"].as_string();
        return Object{{"opened", true}, {"name", name}, {"path", to_utf8(h.project() / (name + ".omp"))}, {"target", "stonebreak"}, {"template", "blank"}};
    });
    for (const bool redo : {false, true}) {
        meta.handle(redo ? "redo" : "undo", [&, redo](const Value& args) -> Reply {
            return h.main.run([&]() -> bool {
                if (text_of(args, "domain") == "texture") return step_texture(&textures, redo);
                History& history = need_model(&h.models)->history();
                return redo ? history.redo() : history.undo();
            });
        });
    }
    leave_out(projects), leave_out(meta);
    box.add(std::move(projects)), box.add(std::move(meta));
}

}  // namespace agent_test
