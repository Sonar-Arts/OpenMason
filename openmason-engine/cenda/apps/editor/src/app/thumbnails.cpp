#include "app/thumbnails.hpp"

#include "core/log.hpp"
#include "model/model_file.hpp"
#include "view/gl.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor {

namespace {

constexpr int kSize = 160;
constexpr std::size_t kJobs = 3;
constexpr auto kLookAgain = std::chrono::seconds(1);

fs::file_time_type written_at(const Asset& a) {
    std::error_code ec;
    return a.packed ? fs::file_time_type{} : fs::last_write_time(a.path, ec);
}

// Over a checker, so that what is empty looks empty.
void over_checker(cenda::omformat::RgbaImage& image) {
    const int square = std::max(1, std::max(image.width, image.height) / 8);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const int back = (x / square + y / square) % 2 ? 0x99 : 0xCC;
            auto* p = &image.pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(x)) * 4];
            const int alpha = p[3];
            for (int c = 0; c < 3; ++c) p[c] = static_cast<std::uint8_t>((p[c] * alpha + back * (255 - alpha)) / 255);
            p[3] = 255;
        }
    }
}

}  // namespace

Thumbnails::Thumbnails(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {
    set_maker("omt", [](const fs::path&, std::string bytes) -> Content {
        cenda::omformat::RgbaImage image = load_texture(bytes);
        if (image.width <= 0) return {};
        over_checker(image);
        return image;
    });
}

Thumbnails::~Thumbnails() {
    for (const auto& [file, e] : entries_) glDeleteTextures(1, &e.picture.texture);
}

const Thumbnails::Picture* Thumbnails::of(const Asset& a) {
    const auto it = entries_.find(a.path);
    if (it != entries_.end()) {
        Entry& e = it->second;
        if (const auto now = Clock::now(); now - e.looked > kLookAgain) {
            e.looked = now;
            if (written_at(a) == e.written) return &e.picture;
        } else {
            return &e.picture;
        }
    }
    // The old one stays until there is a new one.
    const Picture* old = it == entries_.end() ? nullptr : &it->second.picture;
    if (jobs_.size() >= kJobs || std::ranges::find(jobs_, a.path, &Job::file) != jobs_.end()) return old;
    const auto maker = makers_.find(a.type);
    if (maker == makers_.end() && !ModelFile::can_open(a.path, known_)) return old;
    std::optional<std::string> packed;
    if (const GameTarget* t = targets_.active(); a.packed && t) packed = targets_.read(*t, to_utf8(a.path));
    const auto work = [file = a.path, packed = std::move(packed), make = maker == makers_.end() ? Maker() : maker->second,
                       &known = known_]() mutable -> Content {
        if (!packed) packed = read_file(file);
        if (!packed) return {};
        if (make) return make(file, std::move(*packed));
        return ModelFile::open(file, std::move(*packed), known).model({}, {});
    };
    jobs_.push_back({a.path, written_at(a), std::async(std::launch::async, std::move(work))});
    return old;
}

void Thumbnails::update() {
    for (auto job = jobs_.begin(); job != jobs_.end(); ++job) {
        if (job->content.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        Entry e{{}, job->written, Clock::now()};
        try {
            e.picture = show(job->content.get());
        } catch (const std::exception& why) {
            log_warning("No picture of {}: {}", to_utf8(job->file.filename()), why.what());
        }
        forget(job->file);
        entries_[job->file] = e;
        jobs_.erase(job);
        return;  // one a frame: a model takes some of it
    }
}

Thumbnails::Picture Thumbnails::show(Content content) {
    if (const ModelAsset* model = std::get_if<ModelAsset>(&content)) {
        if (!view_) view_ = std::make_unique<Viewport>();
        const GpuModel gpu(*model);
        Camera camera;
        camera.set(5, 25, 215, 35);  // from the front, which is -Z
        camera.frame(model->low, model->high);
        camera.update(1);
        const Scene scene{model, &gpu, nullptr, nullptr, 0};
        ViewOptions options;
        options.grid = false;
        view_->render(kSize, kSize, camera, {&scene, 1}, options);
        return {view_->copy(), kSize, kSize, true};
    }
    if (const auto* image = std::get_if<cenda::omformat::RgbaImage>(&content)) return {upload_picture(*image), image->width, image->height, false};
    return {};
}

void Thumbnails::forget(const fs::path& file) {
    const auto it = entries_.find(file);
    if (it == entries_.end()) return;
    glDeleteTextures(1, &it->second.picture.texture);
    entries_.erase(it);
}

}  // namespace mason::editor
