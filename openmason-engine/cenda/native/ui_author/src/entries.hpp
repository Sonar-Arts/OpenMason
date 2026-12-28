// The container of UI archives: named entries in a ZIP file that every reader sees the same way (wire contract section 2).
#pragma once

#include "record.hpp"

#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::ui::author {

// The bytes of an entry: immutable, shared, hashed at most once.
class Bytes {
public:
    Bytes() : Bytes(std::string()) {}
    explicit Bytes(std::string data) : data_(std::make_shared<Data>(Data{std::move(data), {}})) {}

    const std::string& text() const { return data_->bytes; }
    std::size_t size() const { return data_->bytes.size(); }
    const std::string& sha256() const;
    friend bool operator==(const Bytes& a, const Bytes& b) { return a.data_ == b.data_ || a.text() == b.text(); }

private:
    struct Data {
        std::string bytes;
        std::string sha;  // filled when first asked for; an archive belongs to one thread
    };
    std::shared_ptr<Data> data_;
};

using ByteMap = std::map<std::string, Bytes, std::less<>>;

struct Limits {
    int entries = 4096;
    int64_t entry_bytes = int64_t{64} << 20, total_bytes = int64_t{256} << 20, json_bytes = int64_t{8} << 20;
    int nodes = 20'000, tree_depth = 48, graph_nodes = 10'000;

    Limits with_remaining(int64_t remaining) const;
};

// Entries in the order they were found or put.
class Entries {
public:
    const Bytes* find(std::string_view name) const;
    void put(std::string name, Bytes bytes);        // replaces one of that name
    void put_absent(std::string name, Bytes bytes);  // keeps it
    int64_t total_size() const;
    bool empty() const { return list_.empty(); }
    std::size_t size() const { return list_.size(); }
    auto begin() const { return list_.begin(); }
    auto end() const { return list_.end(); }

private:
    std::vector<std::pair<std::string, Bytes>> list_;
    std::map<std::string, std::size_t, std::less<>> index_;
};

// Why `name` cannot be an entry (or a path inside a project); empty when it can.
std::string path_problem(std::string_view name);
// Names with the same key are one file where case does not count.
std::string collision_key(std::string_view name);
using NameKeys = std::set<std::string, std::less<>>;  // collision keys
// Whether one of `taken` is `name`, a folder it would lie in, or lies in it.
bool name_clashes(std::string_view name, const NameKeys& taken);
bool file_on_path(const std::string& key, const NameKeys& taken);  // a folder of `key` is a file in `taken`
// Every unusable name, collision, and file that is also a folder.
void check_paths(const std::vector<std::string>& names, Findings& findings);

// Throws a FormatError `what` when the bytes are not an archive as the contract has it.
Entries read_zip(std::string_view archive, const Limits& limits, Findings& findings, std::string_view what);
std::string write_zip(const Entries& entries);
// The identity of the content, whatever wrote the archive.
std::string digest(const Entries& entries);

}  // namespace mason::ui::author
