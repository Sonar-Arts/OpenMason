// One kind of contribution (file types, themes, commands ...): items in registration order, each owned by the plugin that
// brought it and unique by id. Built-in features register through it like plugins do.
#pragma once

#include <deque>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

inline constexpr std::string_view kCoreId = "openmason";  // owns the editor's own features

template <typename T>  // has a member `id`
class Registry {
public:
    explicit Registry(std::string kind) : kind_(std::move(kind)) {}

    // Throws std::invalid_argument when the id is empty or taken.
    T& add(std::string_view owner, T item) {
        if (item.id.empty()) throw std::invalid_argument("a " + kind_ + " has no id");
        for (const Entry& e : entries_) {
            if (e.item.id == item.id) {
                throw std::invalid_argument("the " + kind_ + " '" + item.id + "' is already registered by " + e.owner);
            }
        }
        return entries_.emplace_back(std::string(owner), std::move(item)).item;
    }
    void remove_owner(std::string_view owner) {
        std::erase_if(entries_, [&](const Entry& e) { return e.owner == owner; });
    }

    T* find(std::string_view id) {
        for (Entry& e : entries_) {
            if (e.item.id == id) return &e.item;
        }
        return nullptr;
    }
    const T* find(std::string_view id) const { return const_cast<Registry*>(this)->find(id); }
    std::string owner_of(std::string_view id) const {
        for (const Entry& e : entries_) {
            if (e.item.id == id) return e.owner;
        }
        return {};
    }
    // Pointers stay valid until an owner is removed.
    std::vector<T*> all() {
        std::vector<T*> out;
        for (Entry& e : entries_) out.push_back(&e.item);
        return out;
    }
    std::vector<const T*> all() const {
        std::vector<const T*> out;
        for (const Entry& e : entries_) out.push_back(&e.item);
        return out;
    }
    std::size_t size() const { return entries_.size(); }
    const std::string& kind() const { return kind_; }

private:
    struct Entry {
        std::string owner;
        T item;
    };
    std::string kind_;
    std::deque<Entry> entries_;  // items do not move when others are added
};

}  // namespace mason::editor
