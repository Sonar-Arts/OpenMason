// Mason input (mip_*): see mason/input.h.

#include "mason/input.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Action {
    std::string id;
    std::vector<mip_chord> keys;
    std::vector<int32_t> buttons;
};

bool is_key(int32_t key) { return key >= 0 && key < MIP_KEY_COUNT; }
bool is_button(int32_t button) { return button >= 0 && button < MIP_BUTTON_COUNT; }

struct Modifier {
    std::string_view name;
    int32_t bit;
};
constexpr std::array kModifiers{Modifier{"shift", MIP_MOD_SHIFT}, Modifier{"ctrl", MIP_MOD_CONTROL}, Modifier{"alt", MIP_MOD_ALT}, Modifier{"super", MIP_MOD_SUPER}};

mip_chord cleaned(mip_chord c) {
    if (c.modifiers != MIP_ANY_MODIFIERS) c.modifiers &= MIP_MODIFIERS;
    return c;
}

std::optional<int32_t> number(std::string_view s) {
    if (s.starts_with('+')) {
        s.remove_prefix(1);
        if (s.starts_with('-')) return {};
    }
    int32_t v = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (error != std::errc{} || end != s.data() + s.size()) return {};
    return v;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    }
    return out;
}

std::optional<int32_t> modifier(std::string_view name) {
    const std::string n = lower(name);
    if (n == "exact") return 0;
    for (const Modifier& m : kModifiers) {
        if (n == m.name) return m.bit;
    }
    return {};
}

// "257", "32+exact", "90+ctrl+shift"
std::optional<mip_chord> chord(std::string_view s) {
    while (s.ends_with('+')) s.remove_suffix(1);  // settings always could end in one
    const std::size_t plus = s.find('+');
    const auto key = number(s.substr(0, plus));
    if (!key) return {};
    if (plus == s.npos) return mip_chord{*key, MIP_ANY_MODIFIERS};
    int32_t modifiers = 0;
    for (std::string_view rest = s.substr(plus + 1);;) {
        const std::size_t end = rest.find('+');
        const auto bit = modifier(rest.substr(0, end));
        if (!bit) return {};  // no guessing what an unknown one was
        modifiers |= *bit;
        if (end == rest.npos) return mip_chord{*key, modifiers};
        rest.remove_prefix(end + 1);
    }
}

std::string text_of(const Action& a) {
    std::string out;
    for (const mip_chord& c : a.keys) {
        out += "key:" + std::to_string(c.key);
        if (c.modifiers == 0) out += "+exact";
        if (c.modifiers > 0) {
            for (const Modifier& m : kModifiers) {
                if (c.modifiers & m.bit) out.append("+").append(m.name);
            }
        }
        out += '\n';
    }
    for (const int32_t b : a.buttons) out += "pad:" + std::to_string(b) + '\n';
    return out;
}

template <class T>
int32_t copy_out(const std::vector<T>& from, T* out, int32_t capacity) {
    const auto n = static_cast<int32_t>(from.size());
    if (out) std::copy_n(from.begin(), std::clamp(capacity, 0, n), out);
    return n;
}

}  // namespace

struct mip_map {
    std::vector<Action> actions;

    const Action* at(int32_t i) const { return i >= 0 && static_cast<std::size_t>(i) < actions.size() ? &actions[static_cast<std::size_t>(i)] : nullptr; }
    Action* at(int32_t i) { return const_cast<Action*>(std::as_const(*this).at(i)); }
};

struct mip_keys {
    const uint8_t* held;
    mip_key_mask mask;
    void* user;
    std::array<bool, MIP_KEY_COUNT> before{};

    bool masked(int32_t key) const { return mask && mask(user, key) != 0; }
};

extern "C" {

int32_t mip_abi_version(void) { return MIP_ABI_VERSION; }

mip_map* mip_map_create(const char* const* ids, int32_t count) {
    if (count < 0 || (count > 0 && !ids)) return nullptr;
    try {
        mip_map map;
        for (int32_t i = 0; i < count; ++i) {
            if (!ids[i] || std::ranges::any_of(map.actions, [&](const Action& a) { return a.id == ids[i]; })) return nullptr;
            map.actions.push_back({ids[i], {}, {}});
        }
        return new mip_map(std::move(map));
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

mip_map* mip_map_copy(const mip_map* map) {
    try {
        return map ? new mip_map(*map) : nullptr;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

void mip_map_destroy(mip_map* map) { delete map; }

int32_t mip_map_set_keys(mip_map* map, int32_t action, const mip_chord* chords, int32_t count) {
    Action* const a = map ? map->at(action) : nullptr;
    if (!a || count < 0 || (count > 0 && !chords)) return MIP_ERR_ARG;
    try {
        std::vector<mip_chord> keys(chords, chords + count);
        std::ranges::transform(keys, keys.begin(), cleaned);
        a->keys = std::move(keys);
        return MIP_OK;
    } catch (const std::bad_alloc&) {
        return MIP_ERR_ALLOC;
    }
}

int32_t mip_map_set_buttons(mip_map* map, int32_t action, const int32_t* buttons, int32_t count) {
    Action* const a = map ? map->at(action) : nullptr;
    if (!a || count < 0 || (count > 0 && !buttons)) return MIP_ERR_ARG;
    try {
        a->buttons.assign(buttons, buttons + count);
        return MIP_OK;
    } catch (const std::bad_alloc&) {
        return MIP_ERR_ALLOC;
    }
}

int32_t mip_map_keys(const mip_map* map, int32_t action, mip_chord* out, int32_t capacity) {
    const Action* const a = map ? map->at(action) : nullptr;
    return a ? copy_out(a->keys, out, capacity) : MIP_ERR_ARG;
}

int32_t mip_map_buttons(const mip_map* map, int32_t action, int32_t* out, int32_t capacity) {
    const Action* const a = map ? map->at(action) : nullptr;
    return a ? copy_out(a->buttons, out, capacity) : MIP_ERR_ARG;
}

int32_t mip_map_for_key(const mip_map* map, int32_t key, int32_t modifiers) {
    if (!map) return -1;
    int32_t loose = -1;
    for (std::size_t i = 0; i < map->actions.size(); ++i) {
        for (const mip_chord& c : map->actions[i].keys) {
            if (c.key != key) continue;
            if (c.modifiers == (modifiers & MIP_MODIFIERS)) return static_cast<int32_t>(i);
            if (c.modifiers == MIP_ANY_MODIFIERS && loose < 0) loose = static_cast<int32_t>(i);
        }
    }
    return loose;
}

int32_t mip_map_for_button(const mip_map* map, int32_t button) {
    if (!map) return -1;
    const auto at = std::ranges::find_if(map->actions, [&](const Action& a) { return std::ranges::find(a.buttons, button) != a.buttons.end(); });
    return at == map->actions.end() ? -1 : static_cast<int32_t>(at - map->actions.begin());
}

const char* mip_map_text(const mip_map* map, int32_t action) {
    static thread_local std::string text;
    const Action* const a = map ? map->at(action) : nullptr;
    if (!a) return nullptr;
    try {
        text = text_of(*a);
        return text.c_str();
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

int32_t mip_map_read(mip_map* map, const char* id, const char* text) {
    if (!map || !id || !text) return MIP_ERR_ARG;
    const auto action = std::ranges::find(map->actions, std::string_view(id), &Action::id);
    if (action == map->actions.end()) return MIP_OK;
    try {
        std::vector<mip_chord> keys;
        std::vector<int32_t> buttons;
        for (std::string_view rest = text; !rest.empty();) {
            const std::size_t end = rest.find('\n');
            const std::string_view entry = rest.substr(0, end);
            rest.remove_prefix(end == rest.npos ? rest.size() : end + 1);
            if (entry.starts_with("pad:")) {
                if (const auto b = number(entry.substr(4))) buttons.push_back(*b);
            } else if (entry.starts_with("key:")) {
                if (const auto c = chord(entry.substr(4))) keys.push_back(*c);
            }
        }
        if (*text && keys.empty() && buttons.empty()) return MIP_OK;
        action->keys = std::move(keys);
        action->buttons = std::move(buttons);
        return MIP_OK;
    } catch (const std::bad_alloc&) {
        return MIP_ERR_ALLOC;
    }
}

int32_t mip_map_equal(const mip_map* a, const mip_map* b) {
    if (!a || !b) return a == b;
    return std::ranges::equal(a->actions, b->actions, [](const Action& x, const Action& y) {
        return x.id == y.id && x.buttons == y.buttons &&
               std::ranges::equal(x.keys, y.keys, [](mip_chord p, mip_chord q) { return p.key == q.key && p.modifiers == q.modifiers; });
    });
}

mip_keys* mip_keys_create(const uint8_t* held, mip_key_mask mask, void* user) { return held ? new (std::nothrow) mip_keys{held, mask, user} : nullptr; }
void mip_keys_destroy(mip_keys* keys) { delete keys; }

int32_t mip_key_pressed(mip_keys* k, int32_t key) {
    if (!k || !is_key(key)) return 0;
    const auto i = static_cast<std::size_t>(key);
    const bool down = k->held[i] != 0;
    const bool pressed = down && !k->before[i] && !k->masked(key);
    k->before[i] = down;
    return pressed;
}

int32_t mip_key_down(const mip_keys* k, int32_t key) { return k && is_key(key) && k->held[key] != 0 && !k->masked(key); }

void mip_key_forget(mip_keys* k, int32_t key) {
    if (k && is_key(key)) k->before[static_cast<std::size_t>(key)] = false;
}

int32_t mip_action_pressed(mip_keys* k, const mip_map* map, int32_t action) {
    const Action* const a = map ? map->at(action) : nullptr;
    int32_t pressed = 0;
    if (a) {
        for (const mip_chord& c : a->keys) pressed |= mip_key_pressed(k, c.key);  // all of them, so that each keeps up
    }
    return pressed;
}

int32_t mip_action_down(const mip_keys* k, const mip_map* map, int32_t action) {
    const Action* const a = map ? map->at(action) : nullptr;
    return a && std::ranges::any_of(a->keys, [&](const mip_chord& c) { return mip_key_down(k, c.key) != 0; });
}

void mip_action_forget(mip_keys* k, const mip_map* map, int32_t action) {
    if (const Action* const a = map ? map->at(action) : nullptr) {
        for (const mip_chord& c : a->keys) mip_key_forget(k, c.key);
    }
}

void mip_buttons_event(mip_buttons* b, int32_t button, int32_t action) {
    if (b && is_button(button) && (action == MIP_PRESS || action == MIP_RELEASE)) b->down[button] = action == MIP_PRESS;
}

void mip_buttons_clear(mip_buttons* b) {
    if (b) *b = {};
}

}  // extern "C"
