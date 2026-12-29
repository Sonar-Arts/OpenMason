#include "app/thumbnails.hpp"

#include "core/log.hpp"
#include "model/asset_picture.hpp"
#include "model/model_file.hpp"
#include "view/gl.hpp"

#include <imgui.h>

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

}  // namespace

Thumbnails::Thumbnails(const Contributions& known, const GameTargets& targets) : known_(known), targets_(targets) {
    set_maker("omo", [](const fs::path&, std::string bytes) -> Content { return model_picture(bytes); });
    set_maker("omt", [](const fs::path&, std::string bytes) -> Content { return texture_picture(bytes); });
}

Thumbnails::~Thumbnails() {
    for (auto& [file, e] : entries_) free(e.picture);
    for (auto& [frame, p] : retired_) free(p);
}

void Thumbnails::free(Picture& p) {
    // A picture that is drawn at every size is there once.
    const auto end = std::ranges::unique(p.textures).begin();
    glDeleteTextures(static_cast<int>(end - p.textures.begin()), p.textures.data());
}

bool Thumbnails::makes(const Asset& a) const { return makers_.contains(a.type) || ModelFile::can_open(a.path, known_); }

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
    if (!makes(a)) return old;
    const auto maker = makers_.find(a.type);
    std::optional<std::string> packed;
    if (const GameTarget* t = targets_.active(); a.packed && t) packed = targets_.read(*t, to_utf8(a.path));
    const auto work = [file = a.path, packed = std::move(packed), make = maker == makers_.end() ? Maker() : maker->second(),
                       &known = known_]() mutable -> Content {
        if (!packed) packed = read_file(file);
        if (!packed) return {};
        if (make) return make(file, std::move(*packed));
        return ModelFile::open(file, std::move(*packed), known).model({}, {});
    };
    jobs_.push_back({a.path, written_at(a), std::async(std::launch::async, std::move(work))});
    return old;
}

void Thumbnails::retire(Picture p) { retired_.emplace_back(ImGui::GetFrameCount(), p); }

void Thumbnails::update() {
    std::erase_if(retired_, [now = ImGui::GetFrameCount()](auto& r) {
        if (r.first == now) return false;
        free(r.second);
        return true;
    });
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
        Picture p;
        p.textures.fill(view_->copy());
        p.upwards = true;
        return p;
    }
    if (const auto* image = std::get_if<cenda::omformat::RgbaImage>(&content); image && image->width > 0) {
        Picture p;
        for (std::size_t i = 0; i < kSizes.size(); ++i) p.textures[i] = upload_picture(framed_picture(*image, kSizes[i]));
        return p;
    }
    return {};
}

void Thumbnails::forget(const fs::path& file) {
    const auto it = entries_.find(file);
    if (it == entries_.end()) return;
    retire(it->second.picture);
    entries_.erase(it);
}

}  // namespace mason::editor
