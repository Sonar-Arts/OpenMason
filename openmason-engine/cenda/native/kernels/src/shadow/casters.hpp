// The frame's casters (mason/shadow.h): their poses, which of them each view sees, and the instanced draws that
// makes. No GL but in upload() and draw().
#pragma once

#include "../render/gl_api.hpp"
#include "mason/shadow.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mason::shadow {

namespace gl = cenda::gl;

// Texels every GL gives a buffer texture; longer lists go on in another one.
inline constexpr int32_t kPageTexels = 65536;

// A list a shader reads through buffer textures, refilled every frame.
template <typename T, int32_t kPerTexel>
class PagedList {
public:
    struct Run {
        int32_t page;
        int32_t first;  // texel
        T* data;
    };

    void clear() {
        for (Page& p : pages_) p.data.clear();
        filling_ = 0;
    }
    // Room for up to `texels` in one page: all of them if they fit an empty one, or - with `split` - as many as
    // the page has left. Data stays valid until the next call.
    Run add(int32_t texels) {
        if (pages_.empty() || room() < texels) next();
        return take(texels);
    }
    Run add_some(int32_t& texels) {
        if (pages_.empty() || room() == 0) next();
        texels = texels < room() ? texels : room();
        return take(texels);
    }

    // Sends what changed since the last upload. Returns the bytes.
    int64_t upload(gl::GLenum format);
    [[nodiscard]] gl::GLuint texture(int32_t page) const { return pages_[static_cast<size_t>(page)].texture; }
    void destroy();

private:
    struct Page {
        std::vector<T> data;
        size_t sent = 0;  // elements the buffer holds
        size_t capacity = 0;
        gl::GLuint buffer = 0;
        gl::GLuint texture = 0;
        bool changed = false;
    };

    [[nodiscard]] int32_t room() const {
        return kPageTexels - static_cast<int32_t>(pages_[filling_].data.size() / kPerTexel);
    }
    void next() {
        if (!pages_.empty()) filling_++;
        if (filling_ >= pages_.size()) pages_.emplace_back();
    }
    Run take(int32_t texels) {
        Page& p = pages_[filling_];
        const size_t at = p.data.size();
        p.data.resize(at + static_cast<size_t>(texels) * kPerTexel);
        p.changed = true;
        return Run{static_cast<int32_t>(filling_), static_cast<int32_t>(at / kPerTexel), p.data.data() + at};
    }

    std::vector<Page> pages_;
    size_t filling_ = 0;
};

// One draw: instances [first, first + count) of a list page, all of one batch.
struct CasterDraw {
    int32_t batch;
    int32_t page;
    int32_t first;
    int32_t count;
};

// What a view sees.
struct CasterView {
    std::vector<int32_t> casters;
    std::vector<CasterDraw> draws;
};

class Casters {
public:
    struct Caster {
        msd_caster given;
        bool named = false;      // by wanted()
        int32_t models = -1;     // the last one given; they chain
    };

    void clear();
    void add(const msd_caster& caster) { casters_.push_back(Caster{caster}); }
    [[nodiscard]] const std::vector<Caster>& all() const { return casters_; }
    [[nodiscard]] int32_t model_count() const { return static_cast<int32_t>(models_.size()); }

    // Appends the view's casters that were not named yet to the ones wanted() hands out.
    void want(const CasterView& view);
    int32_t wanted(int32_t* out, int32_t capacity);
    void model(int32_t caster, const msd_model& model);

    // Turns every view's casters into draws. Then upload once, and draw view by view.
    void schedule(CasterView* views, size_t count);
    int64_t upload();
    // The program is bound; its uniforms and the first of the four units are given. Returns the draw calls.
    struct Uniforms {
        gl::GLint first = -1;
        gl::GLint weights = -1;
    };
    int32_t draw(const CasterView& view, const Uniforms& at, int32_t unit) const;
    void destroy();

private:
    // Models that share buffers, index ranges and the page their poses lie in.
    struct Batch {
        gl::GLuint vertex_array;
        gl::GLuint influences;
        gl::GLuint morphs;
        int32_t weights;  // see kModelVertex
        int32_t page;
        std::vector<int32_t> ranges;
        std::vector<int32_t> seen;  // poses, while a view is scheduled
    };
    struct Model {
        int32_t batch;
        int32_t pose;
        int32_t next;  // of the same caster, -1 = none
    };

    int32_t batch_of(const msd_model& model, int32_t weights, int32_t page);

    std::vector<Caster> casters_;
    std::vector<int32_t> wanted_;
    size_t handed_out_ = 0;
    std::vector<Model> models_;
    std::vector<Batch> batches_;
    std::unordered_multimap<gl::GLuint, int32_t> by_vertex_array_;
    std::vector<int32_t> touched_;
    PagedList<float, 4> poses_;
    PagedList<int32_t, 1> instances_;
};

}  // namespace mason::shadow
