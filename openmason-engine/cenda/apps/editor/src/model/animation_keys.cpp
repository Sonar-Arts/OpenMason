#include "model/animation_keys.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace mason::editor {

namespace {

const KeyRow* find_chosen(const std::vector<KeyRow>& rows, const KeyChoice& keys) {
    if (!keys.row) return nullptr;
    const auto it = std::ranges::find_if(rows, [&](const KeyRow& row) { return keys.is(row); });
    return it == rows.end() ? nullptr : &*it;
}

bool has_time(const KeyRow& row, float time) { return std::ranges::find(row.times, time) != row.times.end(); }

Array chosen_times(const KeyRow& row, const KeyChoice& keys) {
    Array out;
    for (const float time : keys.times)
        if (has_time(row, time)) out.emplace_back(time);
    return out;
}

const std::string& layer_name(const AnimationState& animation, int layer) {
    return animation.layers.at(static_cast<std::size_t>(layer)).name;
}

Array vector_of(const AnimationState::Vector& v) { return {v[0], v[1], v[2]}; }

// Of a key that is no joint's: those go all at once.
Value removal(const KeyRow& row, const std::string& layer, float time) {
    switch (row.kind) {
        case KeyRow::Kind::effector: return operation("effector_key", {{"effector", row.target}, {"time", time}, {"remove", true}});
        case KeyRow::Kind::shape: return operation("morph_key", {{"layer", layer}, {"morph", row.target}, {"time", time}, {"remove", true}});
        default: return operation("layer_weight", {{"layer", layer}, {"time", time}, {"remove", true}});
    }
}

}  // namespace

std::vector<KeyRow> key_rows(const AnimationState& animation, int layer) {
    std::vector<KeyRow> rows;
    rows.push_back(KeyRow{KeyRow::Kind::notifies, "", "Notifies", -1, {}});
    for (const AnimationState::Notify& n : animation.notifies) rows.back().times.push_back(n.time);
    rows.push_back(KeyRow{KeyRow::Kind::markers, "", "Sync markers", -1, {}});
    for (const AnimationState::Marker& m : animation.markers) rows.back().times.push_back(m.time);
    for (const AnimationState::Effector& e : animation.effectors) {
        rows.push_back(KeyRow{KeyRow::Kind::effector, e.name, "IK " + e.name, -1, {}});
        for (const AnimationState::EffectorKey& k : e.keys) rows.back().times.push_back(k.time);
    }
    if (layer < 0 || static_cast<std::size_t>(layer) >= animation.layers.size()) return rows;

    const AnimationState::Layer& l = animation.layers[static_cast<std::size_t>(layer)];
    if (layer > 0) {
        rows.push_back(KeyRow{KeyRow::Kind::weight, "", "Layer weight", -1, {}});
        for (const AnimationState::Key& k : l.weights) rows.back().times.push_back(k.time);
    }
    for (const AnimationState::Track& track : l.tracks) rows.push_back(KeyRow{KeyRow::Kind::joint, track.target, track.label, track.joint, track.keys});
    for (const AnimationState::Curve& shape : l.shapes) {
        rows.push_back(KeyRow{KeyRow::Kind::shape, shape.name, "shape " + shape.name, -1, {}});
        for (const AnimationState::Key& k : shape.keys) rows.back().times.push_back(k.time);
    }
    return rows;
}

Array remove_keys(const AnimationState& animation, int layer, const KeyChoice& keys) {
    if (!keys.row || keys.times.empty() || layer < 0 || static_cast<std::size_t>(layer) >= animation.layers.size()) return {};
    const auto rows = key_rows(animation, layer);
    const KeyRow* const row = find_chosen(rows, keys);
    if (!row || row->kind == KeyRow::Kind::notifies || row->kind == KeyRow::Kind::markers) return {};

    if (row->kind == KeyRow::Kind::joint) {
        Array times = chosen_times(*row, keys);
        if (times.empty()) return {};
        return {operation("remove_keys", {{"layer", layer_name(animation, layer)}, {"joint", row->target}, {"times", std::move(times)}})};
    }
    const std::string& name = layer_name(animation, layer);
    Array out;
    for (const float time : keys.times) {
        if (has_time(*row, time)) out.push_back(removal(*row, name, time));
    }
    return out;
}

Array move_keys(const AnimationState& animation, int layer, const KeyChoice& keys, float offset) {
    if (offset == 0.f || !keys.row || keys.times.empty() || layer < 0 || static_cast<std::size_t>(layer) >= animation.layers.size()) return {};
    const auto rows = key_rows(animation, layer);
    const KeyRow* const row = find_chosen(rows, keys);
    if (!row || !row->can_move()) return {};

    if (row->kind == KeyRow::Kind::joint) {
        Array times = chosen_times(*row, keys);
        if (times.empty()) return {};
        return {operation("move_keys", {{"layer", layer_name(animation, layer)}, {"joint", row->target}, {"offset", offset}, {"times", std::move(times)}})};
    }
    // All of them go before the first one comes back: it may land where another one was.
    const AnimationState::Layer& l = animation.layers.at(static_cast<std::size_t>(layer));
    Array out;
    for (const float time : row->times) {
        if (keys.times.contains(time)) out.push_back(removal(*row, l.name, time));
    }
    if (row->kind == KeyRow::Kind::effector) {
        for (const AnimationState::EffectorKey& key : animation.effector(row->target)->keys) {
            if (!keys.times.contains(key.time)) continue;
            Object members{{"effector", row->target}, {"time", key.time + offset}, {"pos", vector_of(key.position)}};
            if (key.rotation) members.emplace_back("rot", vector_of(*key.rotation));
            if (key.pole) members.emplace_back("pole", vector_of(*key.pole));
            members.emplace_back("weight", key.weight);
            out.push_back(operation("effector_key", std::move(members)));
        }
        return out;
    }
    const bool shape = row->kind == KeyRow::Kind::shape;
    for (const AnimationState::Key& key : shape ? std::ranges::find(l.shapes, row->target, &AnimationState::Curve::name)->keys : l.weights) {
        if (!keys.times.contains(key.time)) continue;
        Object members{{"layer", l.name}};
        if (shape) members.emplace_back("morph", row->target);
        members.emplace_back("time", key.time + offset);
        members.emplace_back("value", key.value);
        out.push_back(operation(shape ? "morph_key" : "layer_weight", std::move(members)));
    }
    return out;
}

Array ease_keys(const AnimationState& animation, int layer, const KeyChoice& keys, const std::string& easing) {
    if (!keys.row || keys.times.empty()) return {};
    const auto rows = key_rows(animation, layer);
    const KeyRow* const row = find_chosen(rows, keys);
    if (!row || row->kind != KeyRow::Kind::joint) return {};
    Array times = chosen_times(*row, keys);
    if (times.empty()) return {};
    return {operation("easing", {{"layer", layer_name(animation, layer)}, {"joint", row->target}, {"easing", easing}, {"times", std::move(times)}})};
}

Array remove_track(const AnimationState& animation, int layer, const KeyChoice& keys) {
    if (!keys.row) return {};
    const auto rows = key_rows(animation, layer);
    const KeyRow* const row = find_chosen(rows, keys);
    if (!row) return {};
    if (row->kind == KeyRow::Kind::joint)
        return {operation("track", {{"layer", layer_name(animation, layer)}, {"joint", row->target}, {"remove", true}})};
    if (row->kind == KeyRow::Kind::shape)
        return {operation("morph", {{"layer", layer_name(animation, layer)}, {"morph", row->target}, {"keys", Value()}})};
    return {};
}

float value_at(const std::vector<AnimationState::Key>& keys, float time) {
    if (keys.empty()) return 0.f;
    if (time <= keys.front().time) return keys.front().value;
    if (time >= keys.back().time) return keys.back().value;
    const auto upper = std::upper_bound(keys.begin(), keys.end(), time, [](float t, const AnimationState::Key& key) { return t < key.time; });
    const AnimationState::Key& right = *upper;
    const AnimationState::Key& left = *(upper - 1);
    const float span = right.time - left.time;
    if (span == 0.f) return right.value;
    const float share = (time - left.time) / span;
    return left.value + (right.value - left.value) * share;
}

}  // namespace mason::editor
