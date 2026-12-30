// Parts, faces, vertices and materials.
#pragma once

#include "model/mesh_document.hpp"
#include "script/command.hpp"
#include "script/part_mesh.hpp"

namespace mason::editor::script {

struct PartRow {
    int place = 0;  // in the model's list
    std::string id, name, parent;
    bool locked = false;
    std::array<float, 12> placed{};  // origin, position, rotation, scale
    int face_start = 0;
};

struct PartInfo {
    std::string id, name;
    int vertices = 0, faces = 0, triangles = 0;
    Value value() const;  // {id, name, verts, faces, tris}
};

class ModelCommands {
public:
    ModelCommands(MeshDocument::Edit& edit, Trace& trace) : edit_(edit), trace_(trace) {}

    // ---- Parts
    PartInfo create(const Text& shape, const Text& name, const Vector& size, const Vector& position, const Vector& rotation, const Text& parent);
    PartInfo duplicate(const Text& part, const Text& name, const Vector& offset);
    PartInfo mirror(const Text& part, char axis, const Text& name);  // no name: "<part>_mirror"
    void remove(const Text& part);
    PartInfo rename(const Text& part, const Text& name);
    void attach(const Text& part, const Text& parent) { attach(part, parent, true); }  // no parent: it hangs from nothing
    void show(const Text& part, bool visible);

    // ---- Where they are. What is left out stays
    void place(const Text& part, const Vector& origin, const Vector& position, const Vector& rotation, const Vector& scale);
    void move(const Text& part, const Vec3& by);
    void turn(const Text& part, const Vec3& by);
    void scale(const Text& part, const Vec3& by);

    // ---- Faces. Those that make some return them
    Ints facing(const Text& part, const Text& direction) const;
    Ints extrude(const Text& part, const Ints& faces, float offset);  // each along its own normal; it stays the cap
    Ints inset(const Text& part, const Ints& faces, float amount);    // each stays the inner one
    void scale_faces(const Text& part, const Ints& faces, float factor, const Vector& pivot);
    void delete_faces(const Text& part, const Ints& faces);

    // ---- Vertices
    int subdivide(const Text& part, int a, int b, float t);  // the new vertex; -1 when it cannot be told
    void move_vertices(const Text& part, const Ints& vertices, const Vec3& xyz, bool absolute);
    Vec3 vertex(const Text& part, int vertex) const;
    // Everything at once. Without faces each triangle is one.
    PartInfo replace_geometry(const Text& part, const std::vector<float>& vertices, const Ints& triangles, const std::optional<std::vector<float>>& uvs,
                              const std::optional<Ints>& faces);

    // ---- Materials
    int define_material(const Text& name, const std::optional<Ints>& tint, bool emissive, const Text& layer);
    void give_material(const Text& part, const Ints& faces, const Text& material);
    void give_uvs(const Text& part, const Ints& faces, const std::vector<float>& region, int rotation);

    // ---- To look at
    PartInfo info(const Text& part) const;
    std::vector<std::string> names() const;
    Value summary() const { return script::summary(model()); }

    PartRow part(const Text& id_or_name) const;  // throws CommandError, which lists them
    void check_faces(const PartRow& part, const Ints& faces) const;
    std::optional<int> material_named(std::string_view name) const;
    med_model* model() const { return edit_.model(); }

private:
    std::vector<PartRow> parts() const;
    void need_new_name(const Text& name) const;
    void attach(const Text& part, const Text& parent, bool noted);
    void put(int place, const std::array<float, 12>& placed);
    std::map<int, int> give_geometry(const PartRow& part, const PartMesh& mesh);  // what the faces are called now
    Ints ring(const Text& part, const Ints& faces, const char* op, const char* field, float amount);  // an extrusion or an inset

    MeshDocument::Edit& edit_;
    Trace& trace_;
};

}  // namespace mason::editor::script
