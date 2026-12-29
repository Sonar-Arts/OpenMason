// Small pictures of files: those of model/asset_picture for models and textures, and a game's containers as they look. Read and
// decoded on other threads, a few at a time, and only for files that are on screen. A file that is written again gets a new one.
#pragma once

#include "plugin/assets.hpp"
#include "view/viewport.hpp"

#include <array>
#include <chrono>
#include <future>
#include <variant>

namespace mason::editor {

class Thumbnails {
public:
    static constexpr std::array kSizes{64, 32, 16};  // of the grid, the list and the compact list
    struct Picture {
        std::array<unsigned, kSizes.size()> textures{};  // one for each size; 0: the file has none to show
        bool upwards = false;                            // GL's rows
    };
    using Content = std::variant<std::monostate, cenda::omformat::RgbaImage, ModelAsset>;
    // From the file's bytes, on any thread. May throw.
    using Maker = std::function<Content(const fs::path& file, std::string bytes)>;

    Thumbnails(const Contributions& known, const GameTargets& targets);
    ~Thumbnails();
    Thumbnails(const Thumbnails&) = delete;
    Thumbnails& operator=(const Thumbnails&) = delete;

    // For a file type that has none yet: the workspace that edits it brings one.
    void set_maker(std::string type, Maker maker) { set_maker_source(std::move(type), [maker = std::move(maker)] { return maker; }); }
    // The same when it needs something of the window's thread: there it is asked for a maker, for every picture.
    void set_maker_source(std::string type, std::function<Maker()> source) { makers_[std::move(type)] = std::move(source); }

    // Null until it is made; then maybe one without a texture.
    const Picture* of(const Asset& asset);
    bool makes(const Asset& asset) const;  // whether files of its type have one
    void forget(const fs::path& file);
    void update();  // once a frame
    bool busy() const { return !jobs_.empty(); }

private:
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Picture picture;
        fs::file_time_type written;
        Clock::time_point looked;
    };
    struct Job {
        fs::path file;
        fs::file_time_type written;
        std::future<Content> content;
    };
    Picture show(Content content);
    static void free(Picture& p);
    void retire(Picture p);  // it may be in what this frame draws

    const Contributions& known_;
    const GameTargets& targets_;
    std::map<std::string, std::function<Maker()>, std::less<>> makers_;
    std::map<fs::path, Entry> entries_;
    std::vector<Job> jobs_;
    std::vector<std::pair<int, Picture>> retired_;  // with the frame that was
    std::unique_ptr<Viewport> view_;
};

}  // namespace mason::editor
