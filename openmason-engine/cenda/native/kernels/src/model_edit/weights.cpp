#include "weights.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <string_view>

namespace mason::edit {

namespace {

void need(int32_t result) {
    if (result < 0) throw Refused(MED_ERR_ARG, cr_last_error());
}

bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool letter(char c) { return upper(c) || lower(c) || static_cast<unsigned char>(c) >= 0x80; }  // of any alphabet
bool digit(char c) { return c >= '0' && c <= '9'; }
bool divides(char c) { return c == '_' || c == '.' || c == '-' || c == ' '; }

char swapped(char side) {
    switch (side) {
        case 'l': return 'r';
        case 'r': return 'l';
        case 'L': return 'R';
        default: return 'L';
    }
}

// "left" and "right", written as the word was.
std::string swapped(std::string_view word) {
    std::string to = std::tolower(static_cast<unsigned char>(word[0])) == 'l' ? "right" : "left";
    if (std::ranges::all_of(word, upper)) {
        for (char& c : to) c = static_cast<char>(c - 'a' + 'A');
    } else if (upper(word[0])) {
        to[0] = static_cast<char>(to[0] - 'a' + 'A');
    }
    return to;
}

bool starts_word(std::string_view s, size_t at, std::string_view word) {
    if (s.size() - at < word.size()) return false;
    for (size_t i = 0; i < word.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[at + i])) != word[i]) return false;
    }
    return true;
}

}  // namespace

std::optional<std::string> mirrored_name(const std::string& name) {
    const size_t n = name.size();
    const auto with = [&](size_t from, size_t to, const std::string& middle) { return name.substr(0, from) + middle + name.substr(to); };
    // The words, by themselves or as a part of a name in camel case, not inside another word.
    for (size_t at = 0; at < n;) {
        const size_t length = starts_word(name, at, "left") ? 4 : starts_word(name, at, "right") ? 5 : 0;
        if (length == 0) {
            ++at;
            continue;
        }
        const size_t end = at + length;
        const bool begins = at == 0 || !letter(name[at - 1]) || (upper(name[at]) && lower(name[at - 1]));
        const bool ends = end == n || !lower(name[end]);
        if (begins && ends) return with(at, end, swapped(std::string_view(name).substr(at, length)));
        at = end;
    }
    const auto side = [](char c) { return c == 'l' || c == 'r' || c == 'L' || c == 'R'; };
    for (size_t at = 0; at < n; ++at) {
        if (side(name[at]) && (at == 0 || divides(name[at - 1])) && (at + 1 == n || divides(name[at + 1]))) {
            return with(at, at + 1, std::string(1, swapped(name[at])));
        }
    }
    const auto large = [](char c) { return c == 'L' || c == 'R'; };
    if (n >= 2 && large(name[n - 1]) && (lower(name[n - 2]) || digit(name[n - 2]))) return with(n - 1, n, std::string(1, swapped(name[n - 1])));
    if (n >= 3 && large(name[0]) && upper(name[1]) && lower(name[2])) return with(0, 1, std::string(1, swapped(name[0])));
    return std::nullopt;
}

// ---- Vertices that became others -----------------------------------------------------------------------------------------

namespace {

// How many from the first on are the same ones: edits put a part's new vertices behind the old ones, and undoing them takes those away.
// Among several in one place the nearest could be another one.
int32_t unchanged(std::span<const float> a, std::span<const float> b) {
    const size_t n = std::min(a.size(), b.size());
    return std::ranges::equal(a.first(n), b.first(n), cenda::model::jfloat_equals) ? size32(n / 3) : 0;
}

struct DestroySkin {
    void operator()(cr_skin* s) const { cr_skin_destroy(s); }
};
using OwnSkin = std::unique_ptr<cr_skin, DestroySkin>;

OwnSkin made(cr_skin* skin) {
    if (skin == nullptr) throw Refused(MED_ERR_ARG, cr_last_error());
    return OwnSkin(skin);
}

}  // namespace

// The search is cr_skin_transfer's: a skin where each vertex follows a joint of its own number tells which one it took.
std::vector<int32_t> nearest_vertices(std::span<const float> old_xyz, std::span<const float> new_xyz) {
    const int32_t before = size32(old_xyz.size() / 3), after = size32(new_xyz.size() / 3);
    std::vector<int32_t> from(static_cast<size_t>(after), -1);
    if (before == 0 || after == 0) return from;
    const OwnSkin numbers = made(cr_skin_create(before));
    const float one = 1.0f;
    for (int32_t v = 0; v < before; ++v) need(cr_skin_set(numbers.get(), v, &v, &one, 1));
    const OwnSkin taken = made(cr_skin_transfer(numbers.get(), old_xyz.data(), new_xyz.data(), after));
    for (int32_t v = 0; v < after; ++v) cr_skin_get(taken.get(), v, &from[static_cast<size_t>(v)], nullptr, 1);
    const int32_t same = unchanged(old_xyz, new_xyz);
    for (int32_t v = 0; v < same; ++v) from[static_cast<size_t>(v)] = v;
    return from;
}

void Weights::carry(const std::string& part, std::span<const float> old_xyz, std::span<const float> new_xyz) {
    Entry* const e = entry(part);
    if (e == nullptr) return;
    const int32_t after = size32(new_xyz.size() / 3);
    if (cr_skin_vertex_count(e->skin.get()) != size32(old_xyz.size() / 3)) {  // nothing says which is which
        e->skin = owned(cr_skin_create(after));
        return;
    }
    Skin moved = owned(cr_skin_transfer(e->skin.get(), old_xyz.data(), new_xyz.data(), after));
    const int32_t same = unchanged(old_xyz, new_xyz);
    const auto most = static_cast<size_t>(std::max(0, cr_skin_max_influences(e->skin.get())));
    std::vector<int32_t> joints(most), got_joints(most);
    std::vector<float> weights(most), got_weights(most);
    const int32_t room = size32(most);
    for (int32_t v = 0; v < same; ++v) {
        const int32_t n = cr_skin_get(e->skin.get(), v, joints.data(), weights.data(), room);
        const int32_t got = cr_skin_get(moved.get(), v, got_joints.data(), got_weights.data(), room);
        if (n == got && std::equal(joints.begin(), joints.begin() + n, got_joints.begin()) &&
            std::equal(weights.begin(), weights.begin() + n, got_weights.begin())) {
            continue;
        }
        need(cr_skin_set(moved.get(), v, joints.data(), weights.data(), n));
    }
    e->skin = std::move(moved);
}

// ---- The skins ---------------------------------------------------------------------------------------------------------------

Weights::Skin Weights::owned(cr_skin* skin) {
    if (skin == nullptr) throw Refused(MED_ERR_ARG, cr_last_error());
    return Skin(skin, cr_skin_destroy);
}

Weights::Entry* Weights::entry(const std::string& part) {
    const auto found = std::ranges::find(state_.skins, part, &Entry::part);
    return found != state_.skins.end() ? &*found : nullptr;
}

const cr_skin* Weights::of(const std::string& part) const {
    const auto found = std::ranges::find(state_.skins, part, &Entry::part);
    return found != state_.skins.end() ? found->skin.get() : nullptr;
}

int32_t Weights::weighted(const std::string& part) const {
    const cr_skin* const skin = of(part);
    return skin != nullptr ? cr_skin_weighted_count(skin) : 0;
}

int32_t Weights::find_joint(const std::string& id) const {
    const auto found = std::ranges::find(state_.joints, id);
    return found != state_.joints.end() ? static_cast<int32_t>(found - state_.joints.begin()) : -1;
}

int32_t Weights::joint(const std::string& id) {
    if (const int32_t known = find_joint(id); known >= 0) return known;
    state_.joints.push_back(id);
    return size32(state_.joints.size()) - 1;
}

Weights::Rows Weights::rows(const cr_skin* skin) {
    Rows r;
    const int32_t n = cr_skin_weighted_count(skin), total = cr_skin_influence_total(skin);
    need(total);
    r.vertices.resize(static_cast<size_t>(n) + 1);  // never null, also without any
    r.offsets.resize(static_cast<size_t>(n) + 1);
    r.joints.resize(static_cast<size_t>(total) + 1);
    r.weights.resize(static_cast<size_t>(total) + 1);
    need(cr_skin_export(skin, n, total, r.vertices.data(), r.offsets.data(), r.joints.data(), r.weights.data()));
    r.vertices.resize(static_cast<size_t>(n));
    r.joints.resize(static_cast<size_t>(total));
    r.weights.resize(static_cast<size_t>(total));
    return r;
}

cr_skin* Weights::edit(const std::string& part, int32_t vertices) {
    Entry* e = entry(part);
    if (e == nullptr) {
        state_.skins.push_back({part, owned(cr_skin_create(vertices))});
        return state_.skins.back().skin.get();
    }
    if (cr_skin_vertex_count(e->skin.get()) != vertices) e->skin = owned(cr_skin_create(vertices));
    if (e->skin.use_count() > 1) e->skin = owned(cr_skin_clone(e->skin.get()));
    return e->skin.get();
}

void Weights::clear(cr_skin* skin) const {
    const std::vector<int32_t> none(std::max<size_t>(1, state_.joints.size()), -1);
    need(cr_skin_remap_joints(skin, none.data(), size32(none.size())));
}

void Weights::drop(const std::string& part) {
    std::erase_if(state_.skins, [&](const Entry& e) { return e.part == part; });
}

bool Weights::State::same_as(const State& o) const {
    const auto weighted = [](const State& s) {
        std::map<std::string, const cr_skin*> out;
        for (const Entry& e : s.skins) {
            if (cr_skin_weighted_count(e.skin.get()) > 0) out.emplace(e.part, e.skin.get());
        }
        return out;
    };
    const auto a = weighted(*this), b = weighted(o);
    return std::ranges::equal(a, b, [&](const auto& x, const auto& y) {
        if (x.first != y.first) return false;
        if (x.second == y.second) return true;
        const Rows p = rows(x.second), q = rows(y.second);
        if (p.vertices != q.vertices || p.offsets != q.offsets || p.weights != q.weights) return false;
        return std::ranges::equal(p.joints, q.joints,
                                  [&](int32_t j, int32_t k) { return joints[static_cast<size_t>(j)] == o.joints[static_cast<size_t>(k)]; });
    });
}

}  // namespace mason::edit
