// A model: an .omo that is edited, with its undo history. The Model workspace edits through it.
//
// The rules are the engine's (mason/model_edit.h). Every change goes through `edit`, or through `begin` .. `end` when it takes more than
// one frame: one step to undo, whatever it touched, all of it or nothing.
#pragma once

#include "core/document.hpp"
#include "model/mesh_file.hpp"

#include <optional>
#include <span>
#include <utility>

namespace mason::editor {

// The model as it is after an edit.
struct MeshState {
    struct Part {
        std::string id, name, parent;  // parent: a part or a bone; "" = none
        bool visible = true, locked = false;
        std::array<float, 12> placed{};  // origin, position, rotation in degrees, scale
        int face_start = 0, face_count = 0, vertices = 0, triangles = 0;
        int weighted = 0;  // vertices
    };
    struct Bone {
        std::string id, name, parent;     // parent: a bone or a part; "" = none
        std::array<float, 12> placed{};   // origin, position, rotation in degrees, endpoint: where its tail is
        friend bool operator==(const Bone&, const Bone&) = default;
    };
    struct Socket {
        std::string id, name, part, part_name;  // part "" = the model itself
        std::array<float, 9> placed{0, 0, 0, 0, 0, 0, 1, 1, 1};  // position, rotation in degrees, scale
        friend bool operator==(const Socket&, const Socket&) = default;
    };
    struct Key {
        std::string name;
        float value = 0, low = 0, high = 1;
        int rows = 0, parts = 0;
    };
    struct Group {
        std::string name;
        int rows = 0;
    };
    struct Material {
        int id = 0;
        std::string name;
        int layer = 0;  // 0 opaque, 1 cutout, 2 translucent
        bool picture = false;
        std::optional<std::array<float, 4>> color;
    };
    std::vector<Part> parts;
    std::vector<Bone> bones;
    std::vector<Socket> sockets;
    std::vector<Key> keys;
    std::vector<Group> groups;
    std::vector<Material> materials;  // without the default one
    int vertices = 0, edges = 0, faces = 0, triangles = 0;

    int part(std::string_view id) const;      // its place; -1: none
    int part_of_face(int face) const;         // -1: none
    int bone(std::string_view id) const;
    int socket(std::string_view id) const;
    int key(std::string_view name) const;
    int group(std::string_view name) const;
};

class MeshDocument : public Document {
public:
    static constexpr std::string_view kExtension = ".omo";

    // Throws std::runtime_error.
    explicit MeshDocument(const fs::path& file, NewId new_id = random_id);
    // Something new, or imported: it has no file yet.
    MeshDocument(std::string name, std::string_view omo, NewId new_id = random_id);

    // ---- To look at. Edits go through the functions below.
    med_model* model() const { return file_.model.get(); }
    const MeshFile& file() const { return file_; }
    // Never null. It stays as it is when the model changes; the next call then gives another one.
    std::shared_ptr<const MeshState> state() const;
    std::int64_t revision() const { return revision_; }  // another one after every change, also in the middle of a drag
    // Another one when vertices may have other numbers: whoever keeps some has to let them go. Undo brings back the one of that time.
    std::int64_t numbering() const { return numbering_; }
    // An array of the derived mesh (CO_MESH_A_*), valid until the next change.
    template <typename T>
    std::span<const T> derived(std::int32_t which) const {
        const void* data = nullptr;
        const std::int64_t n = mesh_ ? co_mesh_array(mesh_.get(), which, &data) : 0;
        return n > 0 ? std::span<const T>(static_cast<const T*>(data), static_cast<std::size_t>(n)) : std::span<const T>();
    }
    const co_mesh* derived() const { return mesh_.get(); }

    // ---- Edits
    // What an edit works on.
    class Edit {
    public:
        med_model* model() const { return d_.model(); }
        MeshFile& file() const { return d_.file_; }
        // For one call of a med_ function: each needs its own.
        med_change* change();
        // Throws std::runtime_error with the engine's reason when `result` is an error. MED_NONE is none.
        std::int32_t check(std::int32_t result) const;
        std::string new_id() const { return d_.new_id_(); }

    private:
        friend class MeshDocument;
        explicit Edit(MeshDocument& d) : d_(d) {}
        MeshDocument& d_;
        std::vector<std::unique_ptr<med_change>> changes_;
    };
    using What = std::function<void(Edit&)>;
    // False when nothing is different afterwards: then there is no step. What it throws goes on, and the model is as before. Steps in a row with
    // the same merge_key are one, until seal().
    bool edit(const std::string& label, const What& what, const std::string& merge_key = {});
    void seal() { steps().seal(); }

    // A change over several frames, one step. While it is open nothing else edits.
    void begin(const std::string& label);
    void go_on(const What& what);
    bool end(const std::string& label = {});  // as edit(). A label: what it turned out to be, instead of the one it began with
    void cancel();                            // the model is as it was at begin()
    bool busy() const { return open_.has_value(); }

    // ---- For the picture: what changed since the last call.
    struct Changes {
        std::int32_t flags = 0;                         // MED_*
        std::vector<std::array<std::int32_t, 2>> moved;  // with MED_MOVED and without MED_WHOLE: first corner, how many
        bool pictures = false;                           // materials or their pictures
    };
    Changes take_changes() { return std::exchange(changes_, {}); }

    std::string_view type() const override { return "omo"; }
    // As it was read, to the byte, while nothing in it differs from that.
    std::string bytes() const override;

private:
    struct Kept {
        std::shared_ptr<med_snapshot> model;
        MeshFile::Pictures pictures;
        std::shared_ptr<const std::string> own_texture;
        std::string name;
        std::array<float, 9> placed{};
        std::int64_t numbering = 0;
        bool same_as(const Kept& o) const;
    };
    struct Open {
        std::string label;
        Kept before;
    };

    void open(std::string_view omo);
    Kept keep() const;
    void go_back(const Kept& to);
    void changed(const med_change& c);
    void close_holds();
    bool push(const std::string& label, const std::string& merge_key, const Kept& before);
    StepHistory& steps() { return static_cast<StepHistory&>(*history_); }

    NewId new_id_;
    MeshFile file_;
    std::string read_;  // what was opened; "" = something new
    Kept opened_;       // the model as it was then
    mutable Handle<co_mesh, co_mesh_destroy> mesh_;  // writing a file may derive it again
    std::optional<Open> open_;
    mutable Changes changes_;
    std::int64_t revision_ = 0, numbering_ = 0, last_numbering_ = 0;
    mutable std::shared_ptr<const MeshState> state_;
    mutable std::int64_t state_revision_ = -1;
};

}  // namespace mason::editor
