// What hangs on a model beside its mesh: bones, sockets, weights, shape keys and vertex groups (mason/model_rig.h), and what is done with
// several of them at once.
#pragma once

#include "skeleton.hpp"
#include "vertex_data.hpp"
#include "weights.hpp"

#include <map>
#include <unordered_map>

namespace mason::edit {

struct Socket {
    std::string id, name;
    std::optional<std::string> part, part_name;
    V3 position{0, 0, 0}, rotation{0, 0, 0}, scale{1, 1, 1};
    bool operator==(const Socket& o) const;
};

class Rigging {
public:
    Skeleton skeleton;
    Weights weights;
    VertexData data;

    const std::vector<Socket>& sockets() const { return *sockets_; }
    const Socket& socket(int32_t place) const;
    void load_sockets(std::vector<Socket> sockets) { sockets_ = Shared(std::move(sockets)); }
    int32_t put_socket(Socket socket);  // the last one then; its place
    void remove_socket(int32_t place);
    // In the middle of a polygon of the model, its +Z along the normal.
    int32_t add_socket_on(std::span<const V3> polygon, V3 normal, const std::string& id, const std::string& name, const Part* part);

    // ---- In step with the parts
    // After anything that may have changed them: rows go along with their vertices. Returns what changed (MED_WEIGHTS, MED_KEYS).
    int32_t follow(const Parts& parts);
    // The rows fit the parts as they are (after restore and load).
    void adopt(const Parts& parts);

    // ---- Weights. Each returns how many it wrote or took away.
    int32_t bind(Parts& parts, std::span<const int32_t> places, std::optional<std::span<const int32_t>> bones, float falloff, float min_weight,
                 int32_t max_joints);
    int32_t clear(const Parts& parts, std::span<const int32_t> places);
    int32_t normalize(const Parts& parts, std::span<const int32_t> places);
    int32_t prune(const Parts& parts, std::span<const int32_t> places, float below);
    int32_t mirror(Parts& parts, std::span<const int32_t> places, int32_t axis, int32_t from_sign, float tolerance);
    int32_t paint(Parts& parts, std::span<const int32_t> places, V3 center, float radius, const std::string& joint, int32_t mode, float strength);
    std::vector<float> weights_of(const Parts& parts, int32_t part, const std::string& joint) const;

    // ---- A shape key from moved vertices
    void begin_key(const Parts& parts);
    bool begun() const { return basis_.has_value(); }
    void cancel_key() { basis_.reset(); }
    // Makes it, and puts the vertices back. Returns its place.
    int32_t capture_key(Parts& parts, std::string_view name, bool replace);

    // ---- Undo. What was begun for a key is no part of it.
    struct State {
        Skeleton::State bones;
        Shared<std::vector<Socket>> sockets;
        Weights::State weights;
        VertexData::State data;
        bool same_as(const State& o) const;
    };
    State capture() const { return {skeleton.capture(), sockets_, weights.capture(), data.capture()}; }
    // Returns what is different now (MED_BONES, MED_WEIGHTS, MED_KEYS).
    int32_t restore(const State& s);

private:
    // The part's vertices in the space of the model.
    const std::vector<float>& positions(Parts& parts, int32_t part);
    std::vector<int32_t> partners(const Parts& parts);

    struct Placed {
        Shared<Geometry> geometry;
        Matrix matrix;
        std::vector<float> positions;
    };
    Shared<std::vector<Socket>> sockets_;
    std::map<std::string, Shared<Geometry>> known_;  // of the parts that have rows, as these fit them
    std::unordered_map<std::string, Placed> placed_;
    std::optional<std::vector<std::pair<std::string, std::vector<float>>>> basis_;
};

}  // namespace mason::edit
