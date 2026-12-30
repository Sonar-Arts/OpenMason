#include "model/held_items.hpp"

#include "core/log.hpp"
#include "model/model_file.hpp"

#include "cenda/socket.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace mason::editor {

namespace {

using Matrix = HeldItem::Matrix;
using Sockets = Handle<cr_sockets, cr_sockets_destroy>;

constexpr float kNowhere[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

Matrix times(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t k = 0; k < 4; ++k) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        }
    }
    return out;
}

// Moved, turned (degrees, about X, then Y, then Z), scaled: as the engine places a socket.
Matrix matrix_of(const HeldPlace& p) {
    const Sockets one(cr_sockets_create(nullptr));
    Matrix out{};
    if (!one || cr_sockets_add(one.get(), "it", CR_SOCKET_ROOT, p.position.data(), p.rotation.data(), p.scale.data(), CR_SOCKET_HOST) < 0 ||
        cr_sockets_get(one.get(), 0, nullptr, nullptr, nullptr, out.data()) < 0) {
        throw std::runtime_error("its grip is no place");
    }
    return out;
}

// Its middle on the origin, its longest side 1.
Matrix fitted(const ModelAsset& model) {
    Matrix out{};
    float longest = 0;
    for (std::size_t i = 0; i < 3; ++i) longest = std::max(longest, model.high[i] - model.low[i]);
    const float scale = longest > 1e-4f ? 1 / longest : 1;
    for (std::size_t i = 0; i < 3; ++i) {
        out[i * 5] = scale;
        out[12 + i] = -(model.low[i] + model.high[i]) / 2 * scale;
    }
    out[15] = 1;
    return out;
}

const Value* first_of(const Value& in, const std::vector<std::string>& pointers) {
    for (const std::string& p : pointers) {
        if (const Value& v = in.at_pointer(p); !v.is_null()) return &v;
    }
    return nullptr;
}

// {socket, position, rotation, scale}, all but the first optional; scale is one number or three.
std::pair<std::string, HeldPlace> grip_of(const Value& v) {
    const auto numbers = [&](const char* key, std::array<float, 3> usual) {
        const Value& of = v[key];
        if (of.is_null()) return usual;
        if (of.is_number()) return std::array{static_cast<float>(of.as_number(0)), static_cast<float>(of.as_number(0)), static_cast<float>(of.as_number(0))};
        const Array* const a = of.array();
        if (!a || a->size() != 3) throw std::runtime_error(std::string("its grip's ") + key + " must be three numbers");
        for (std::size_t i = 0; i < 3; ++i) usual[i] = static_cast<float>((*a)[i].as_number(0));
        return usual;
    };
    const std::string socket = v["socket"].as_string();
    if (socket.empty()) throw std::runtime_error("its grip names no socket");
    return {socket, {numbers("position", {}), numbers("rotation", {}), numbers("scale", {1, 1, 1})}};
}

}  // namespace

const HeldItemSource* HeldItems::source_of(const std::string& id) const {
    return known_.held_items.find(id.substr(0, id.rfind(':')));
}

bool HeldItems::any() const {
    const GameTarget* const t = targets_.active();
    return t && std::ranges::any_of(known_.held_items.all(), [&](const HeldItemSource* s) { return t->folders.contains(s->folder); });
}

void HeldItems::forget() {
    listed_ = false;
    list_.clear();
    read_.clear();
}

const std::vector<HeldItems::Listed>& HeldItems::list() {
    const GameTarget* const t = targets_.active();
    const std::string now = t ? t->id : "";
    if (now != std::exchange(target_, now)) forget();
    if (std::exchange(listed_, true) || !t) return list_;
    for (const HeldItemSource* s : known_.held_items.all()) {
        const auto folder = t->folders.find(s->folder);
        if (folder == t->folders.end()) continue;
        const auto first = static_cast<std::ptrdiff_t>(list_.size());
        for (const std::string& path : targets_.list(*t, folder->second)) {
            const fs::path file = from_utf8(path);
            if (!ModelFile::can_open(file, known_)) continue;
            try {
                auto bytes = targets_.read(*t, path);
                if (!bytes) throw std::runtime_error("cannot be read");
                list_.push_back({s->id + ":" + to_utf8(file.stem()), ModelFile::open(file, std::move(*bytes), known_).title(), path, s->title});
            } catch (const std::exception& e) {
                log_warning("{}: {}", path, e.what());
            }
        }
        std::ranges::stable_sort(list_.begin() + first, list_.end(), {}, [](const Listed& l) { return lower(l.label); });
    }
    return list_;
}

HeldItem HeldItems::load(const HeldItemSource& source, const Listed& item) const {
    const GameTarget& t = *targets_.active();
    auto bytes = targets_.read(t, item.path);
    if (!bytes) throw std::runtime_error("cannot be read");
    const ModelFile file = ModelFile::open(from_utf8(item.path), std::move(*bytes), known_);
    Value usual;
    const Value* grip = first_of(file.manifest(), source.grip);
    if (!grip && !source.defaults_file.empty()) {
        const auto text = targets_.read(t, source.defaults_file);
        const auto json = text ? parse_json(*text) : std::nullopt;
        if (!json) throw std::runtime_error("the game's " + source.defaults_file + " cannot be read");
        usual = *json;
        const auto rule = std::ranges::find_if(source.defaults, [&](const HeldItemSource::Default& d) {
            return (d.when.empty() || first_of(file.manifest(), d.when)) &&
                   std::ranges::all_of(d.is, [&](const auto& i) { return file.manifest().at_pointer(i.first).as_string() == i.second; });
        });
        if (rule != source.defaults.end()) grip = first_of(usual, {rule->grip});
    }
    if (!grip) throw std::runtime_error("the game has no grip for it");
    const auto [socket, place] = grip_of(*grip);
    ModelAsset model = file.model({}, {});
    Matrix offset = times(matrix_of(place), matrix_of(source.frame));
    if (source.fit) offset = times(offset, fitted(model));
    return {item.id, item.label, socket, offset, std::move(model)};
}

std::shared_ptr<const HeldItem> HeldItems::find(const std::string& id, std::string* problem) {
    const auto& all = list();
    if (const auto known = read_.find(id); known != read_.end()) {
        if (problem) *problem = known->second.problem;
        return known->second.item;
    }
    Read& r = read_[id];
    const auto it = std::ranges::find(all, id, &Listed::id);
    const HeldItemSource* const source = source_of(id);
    if (it == all.end() || !source) {
        r.problem = "The game has no " + id;
    } else {
        try {
            r.item = std::make_shared<const HeldItem>(load(*source, *it));
        } catch (const std::exception& e) {
            r.problem = it->label + ": " + e.what();
        }
    }
    if (problem) *problem = r.problem;
    return r.item;
}

std::optional<Matrix> held_at(const HeldItem& item, const CharacterDocument& character, const float* skin, std::string* problem) {
    const auto say = [&](std::string why) {
        if (problem) *problem = std::move(why);
        return std::nullopt;
    };
    const Sockets sockets(cr_sockets_create(character.rig()));
    if (!sockets) return say("no memory");
    for (const ModelSocket& s : character.model().sockets) {
        // Of two with one name the first counts; one whose joint is gone is none.
        if (s.name.empty() || cr_sockets_find(sockets.get(), s.name.c_str()) >= 0) continue;
        cr_sockets_add_ref(sockets.get(), s.name.c_str(), s.joint.c_str(), s.joint_name.c_str(), s.position.data(), s.rotation.data(), s.scale.data(), CR_SOCKET_OMO);
    }
    cc_char_sockets_into(character.definition(), sockets.get(), nullptr);
    const int at = cr_sockets_find(sockets.get(), item.socket.c_str());
    if (at < 0) return say("The model has no socket " + item.socket);
    Matrix place{};
    if (!skin || cr_sockets_frame(sockets.get(), at, skin, static_cast<std::int32_t>(character.joints().size()), kNowhere, nullptr, place.data()) < 0) {
        return say("The socket " + item.socket + " is not in this pose");
    }
    if (problem) problem->clear();
    return times(place, item.offset);
}

}  // namespace mason::editor
