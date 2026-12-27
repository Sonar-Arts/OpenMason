// A map from int32 that lists its entries in the order java.util.HashMap<Integer, V> does: by bucket, then as they came.
// Model files hold mappings and materials in that order, so another one would change files that nobody edited. (A bucket
// Java turns into a tree, 9 ids that collide in 64 or more buckets, is listed like any other.)
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace mason::edit {

template <typename V>
class IntMap {
public:
    size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

    const V* find(int32_t key) const {
        for (int32_t n = head(key); n >= 0; n = nodes_[static_cast<size_t>(n)].next) {
            if (nodes_[static_cast<size_t>(n)].key == key) return &nodes_[static_cast<size_t>(n)].value;
        }
        return nullptr;
    }
    V* find(int32_t key) { return const_cast<V*>(std::as_const(*this).find(key)); }
    bool contains(int32_t key) const { return find(key) != nullptr; }

    // The value's place, made if the key is new.
    V& operator[](int32_t key) {
        if (table_.empty()) table_.assign(16, -1);
        int32_t* link = &table_[bucket(key)];
        int32_t before = 0;
        while (*link >= 0) {
            Node& node = nodes_[static_cast<size_t>(*link)];
            if (node.key == key) return node.value;
            link = &node.next;
            ++before;
        }
        int32_t n;
        if (free_ >= 0) {
            n = free_;
            free_ = nodes_[static_cast<size_t>(n)].next;
            nodes_[static_cast<size_t>(n)] = {key, -1, V{}};
            *link = n;
        } else {
            n = static_cast<int32_t>(nodes_.size());
            *link = n;  // before the nodes move
            nodes_.push_back({key, -1, V{}});
        }
        ++size_;
        if (before >= 8 && table_.size() < 64) grow();
        if (size_ > threshold()) grow();
        return nodes_[static_cast<size_t>(n)].value;
    }

    bool erase(int32_t key) {
        if (table_.empty()) return false;
        for (int32_t* link = &table_[bucket(key)]; *link >= 0; link = &nodes_[static_cast<size_t>(*link)].next) {
            const int32_t n = *link;
            Node& node = nodes_[static_cast<size_t>(n)];
            if (node.key != key) continue;
            *link = node.next;
            node.value = V{};
            node.next = free_;
            free_ = n;
            --size_;
            return true;
        }
        return false;
    }

    // HashMap.putAll makes room for the other map's size first.
    void put_all(const IntMap& other) {
        if (other.empty()) return;
        if (table_.empty()) {
            size_t capacity = 1;
            while (capacity * 3 < other.size() * 4) capacity *= 2;
            table_.assign(capacity, -1);
        }
        while (other.size() > threshold()) grow();
        other.each([&](int32_t key, const V& value) { (*this)[key] = value; });
    }

    // Keeps its number of buckets, as HashMap.clear does.
    void clear() {
        table_.assign(table_.size(), -1);
        nodes_.clear();
        free_ = -1;
        size_ = 0;
    }

    template <typename F>
    void each(F&& f) const {
        for (int32_t first : table_) {
            for (int32_t n = first; n >= 0; n = nodes_[static_cast<size_t>(n)].next) {
                f(nodes_[static_cast<size_t>(n)].key, nodes_[static_cast<size_t>(n)].value);
            }
        }
    }

private:
    struct Node {
        int32_t key;
        int32_t next;
        V value;
    };

    size_t threshold() const { return table_.size() * 3 / 4; }
    size_t bucket(int32_t key) const {
        const auto h = static_cast<uint32_t>(key);
        return (h ^ (h >> 16)) & (table_.size() - 1);
    }
    int32_t head(int32_t key) const { return table_.empty() ? -1 : table_[bucket(key)]; }

    void grow() {
        std::vector<int32_t> order;
        order.reserve(size_);
        for (int32_t first : table_) {
            for (int32_t n = first; n >= 0; n = nodes_[static_cast<size_t>(n)].next) order.push_back(n);
        }
        table_.assign(table_.size() * 2, -1);
        std::vector<int32_t> last(table_.size(), -1);
        for (int32_t n : order) {
            nodes_[static_cast<size_t>(n)].next = -1;
            const size_t b = bucket(nodes_[static_cast<size_t>(n)].key);
            if (last[b] >= 0) {
                nodes_[static_cast<size_t>(last[b])].next = n;
            } else {
                table_[b] = n;
            }
            last[b] = n;
        }
    }

    std::vector<int32_t> table_;
    std::vector<Node> nodes_;
    int32_t free_ = -1;
    size_t size_ = 0;
};

}  // namespace mason::edit
