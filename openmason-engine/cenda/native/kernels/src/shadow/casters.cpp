#include "casters.hpp"

#include <algorithm>
#include <cstring>

namespace mason::shadow {

// ---- lists on the GPU ---------------------------------------------------------------------------------------

template <typename T, int32_t kPerTexel>
int64_t PagedList<T, kPerTexel>::upload(gl::GLenum format) {
    const gl::Api& g = gl::api();
    int64_t bytes = 0;
    for (Page& p : pages_) {
        if (!p.changed || p.data.empty()) continue;
        p.changed = false;
        const bool grows = p.data.size() > p.capacity;
        if (p.buffer == 0) {
            g.glGenBuffers(1, &p.buffer);
            g.glGenTextures(1, &p.texture);
        }
        if (grows) {
            p.capacity = std::min(std::max(p.data.size() * 2, size_t{4096}),
                                  static_cast<size_t>(kPageTexels) * kPerTexel);
        }
        g.glBindBuffer(gl::TEXTURE_BUFFER, p.buffer);
        // A new store each time: draws still reading the last one are not waited for.
        g.glBufferData(gl::TEXTURE_BUFFER, static_cast<gl::GLsizeiptr>(p.capacity * sizeof(T)), nullptr, gl::STREAM_DRAW);
        const auto size = static_cast<gl::GLsizeiptr>(p.data.size() * sizeof(T));
        g.glBufferSubData(gl::TEXTURE_BUFFER, 0, size, p.data.data());
        bytes += size;
        if (grows) {
            g.glBindTexture(gl::TEXTURE_BUFFER, p.texture);
            g.glTexBuffer(gl::TEXTURE_BUFFER, format, p.buffer);
            g.glBindTexture(gl::TEXTURE_BUFFER, 0);
        }
    }
    g.glBindBuffer(gl::TEXTURE_BUFFER, 0);
    return bytes;
}

template <typename T, int32_t kPerTexel>
void PagedList<T, kPerTexel>::destroy() {
    if (gl::loaded()) {
        const gl::Api& g = gl::api();
        for (Page& p : pages_) {
            if (p.buffer == 0) continue;
            g.glDeleteTextures(1, &p.texture);
            g.glDeleteBuffers(1, &p.buffer);
        }
    }
    pages_.clear();
    filling_ = 0;
}

// ---- casters --------------------------------------------------------------------------------------------------

void Casters::clear() {
    casters_.clear();
    wanted_.clear();
    handed_out_ = 0;
    models_.clear();
    batches_.clear();
    by_vertex_array_.clear();
    poses_.clear();
}

void Casters::want(const CasterView& view) {
    for (const int32_t c : view.casters) {
        Caster& caster = casters_[static_cast<size_t>(c)];
        if (caster.named) continue;
        caster.named = true;
        wanted_.push_back(c);
    }
}

int32_t Casters::wanted(int32_t* out, int32_t capacity) {
    const size_t n = std::min(static_cast<size_t>(capacity), wanted_.size() - handed_out_);
    std::copy_n(wanted_.begin() + static_cast<std::ptrdiff_t>(handed_out_), n, out);
    handed_out_ += n;
    return static_cast<int32_t>(n);
}

int32_t Casters::batch_of(const msd_model& model, int32_t weights, int32_t page) {
    const size_t numbers = static_cast<size_t>(model.range_count) * 2;
    const auto [from, to] = by_vertex_array_.equal_range(model.vertex_array);
    for (auto it = from; it != to; ++it) {
        const Batch& b = batches_[static_cast<size_t>(it->second)];
        if (b.page == page && b.weights == weights && b.influences == model.influences
            && b.morphs == model.morph_records && b.ranges.size() == numbers
            && std::equal(b.ranges.begin(), b.ranges.end(), model.ranges)) {
            return it->second;
        }
    }
    const auto at = static_cast<int32_t>(batches_.size());
    batches_.push_back(Batch{model.vertex_array, model.influences, model.morph_records, weights, page,
                             std::vector<int32_t>(model.ranges, model.ranges + numbers), {}});
    by_vertex_array_.emplace(model.vertex_array, at);
    return at;
}

void Casters::model(int32_t caster, const msd_model& model) {
    if (model.range_count == 0) return;
    const bool morphs = model.morph_records != 0 && model.morph_count > 0;
    const int32_t weights = morphs ? 4 + model.joint_count * 4 : 0;
    const int32_t texels = 4 + model.joint_count * 4 + (morphs ? (model.morph_count + 3) / 4 : 0);
    const auto run = poses_.add(texels);
    static constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::memcpy(run.data, model.base != nullptr ? model.base : kIdentity, sizeof(kIdentity));
    std::memcpy(run.data + 16, model.joints, static_cast<size_t>(model.joint_count) * sizeof(kIdentity));
    if (morphs) {
        std::memcpy(run.data + static_cast<size_t>(weights) * 4, model.morph_weights,
                    static_cast<size_t>(model.morph_count) * sizeof(float));
    }
    Caster& c = casters_[static_cast<size_t>(caster)];
    models_.push_back(Model{batch_of(model, weights, run.page), run.first, c.models});
    c.models = static_cast<int32_t>(models_.size()) - 1;
}

void Casters::schedule(CasterView* views, size_t count) {
    instances_.clear();
    for (size_t v = 0; v < count; v++) {
        views[v].draws.clear();
        touched_.clear();
        for (const int32_t c : views[v].casters) {
            for (int32_t m = casters_[static_cast<size_t>(c)].models; m >= 0; m = models_[static_cast<size_t>(m)].next) {
                const Model& model = models_[static_cast<size_t>(m)];
                Batch& batch = batches_[static_cast<size_t>(model.batch)];
                if (batch.seen.empty()) touched_.push_back(model.batch);
                batch.seen.push_back(model.pose);
            }
        }
        for (const int32_t b : touched_) {
            std::vector<int32_t>& seen = batches_[static_cast<size_t>(b)].seen;
            for (size_t done = 0; done < seen.size();) {
                auto n = static_cast<int32_t>(std::min(seen.size() - done, static_cast<size_t>(kPageTexels)));
                const auto run = instances_.add_some(n);
                std::copy_n(seen.begin() + static_cast<std::ptrdiff_t>(done), n, run.data);
                views[v].draws.push_back(CasterDraw{b, run.page, run.first, n});
                done += static_cast<size_t>(n);
            }
            seen.clear();
        }
    }
}

int64_t Casters::upload() { return poses_.upload(gl::RGBA32F) + instances_.upload(gl::R32I); }

int32_t Casters::draw(const CasterView& view, const Uniforms& at, int32_t unit) const {
    const gl::Api& g = gl::api();
    gl::GLuint bound[4] = {0, 0, 0, 0};
    const auto bind = [&](int32_t slot, gl::GLuint texture) {
        if (texture == 0 || bound[slot] == texture) return;
        bound[slot] = texture;
        g.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit + slot));
        g.glBindTexture(gl::TEXTURE_BUFFER, texture);
    };
    int32_t calls = 0;
    for (const CasterDraw& d : view.draws) {
        const Batch& b = batches_[static_cast<size_t>(d.batch)];
        bind(0, poses_.texture(b.page));
        bind(1, b.influences);
        bind(2, b.morphs);
        bind(3, instances_.texture(d.page));
        g.glUniform1i(at.first, d.first);
        g.glUniform1i(at.weights, b.weights);
        g.glBindVertexArray(b.vertex_array);
        for (size_t r = 0; r < b.ranges.size(); r += 2) {
            g.glDrawElementsInstanced(gl::TRIANGLES, b.ranges[r + 1], gl::UNSIGNED_INT,
                                      reinterpret_cast<const void*>(static_cast<intptr_t>(b.ranges[r]) * 4), d.count);
            calls++;
        }
    }
    return calls;
}

void Casters::destroy() {
    clear();
    poses_.destroy();
    instances_.destroy();
}

}  // namespace mason::shadow
