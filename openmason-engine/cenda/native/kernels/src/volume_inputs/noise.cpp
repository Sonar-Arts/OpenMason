// Tileable noise volumes (mason/volume_inputs.h, 1). The shape / detail split of real-time cloud renderers
// (Schneider, "The Real-time Volumetric Cloudscapes of Horizon Zero Dawn", SIGGRAPH 2015): Worley's round
// clumped cells are a cumulus' billows, the Perlin noise keeps them one body, finer Worley frays the edges.
//
// The bytes are pinned (VolumeNoiseParityTest): keep the order of every float operation.

#include "inputs.hpp"

#include "../render/gl_guard.hpp"
#include "../render/gl_util.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <thread>
#include <vector>

using namespace mason::volume_inputs;

namespace {

uint32_t hash(int x, int y, int z, int salt) {  // the salt keeps octaves of different periods uncorrelated
    uint32_t h = static_cast<uint32_t>(x) * 0x8DA6B343U ^ static_cast<uint32_t>(y) * 0xD8163841U
                 ^ static_cast<uint32_t>(z) * 0xCB1AB31FU ^ static_cast<uint32_t>(salt) * 0x61C88647U;
    h ^= h >> 15;
    h *= 0x2C1B3C6DU;
    h ^= h >> 12;
    h *= 0x297A2D39U;
    h ^= h >> 15;
    return h;
}

float unit(uint32_t h) { return static_cast<float>(h >> 8) * (1.0F / 16777216.0F); }

int wrap(int v, int n) {
    const int r = v % n;
    return r < 0 ? r + n : r;
}

float clamp01(float v) { return v > 0.0F ? (v < 1.0F ? v : 1.0F) : 0.0F; }  // 0 for a NaN

float remap(float v, float lo, float hi, float to_lo, float to_hi) {
    return to_lo + (v - lo) / (hi - lo) * (to_hi - to_lo);
}

// 1 at a feature point, falling to 0 a cell away; `cells` a side, wrapping over the unit tile.
float worley(float x, float y, float z, int cells) {
    const float px = x * static_cast<float>(cells);
    const float py = y * static_cast<float>(cells);
    const float pz = z * static_cast<float>(cells);
    const int cx = static_cast<int>(std::floor(px));
    const int cy = static_cast<int>(std::floor(py));
    const int cz = static_cast<int>(std::floor(pz));
    float best = std::numeric_limits<float>::max();
    for (int iz = cz - 1; iz <= cz + 1; iz++) {
        for (int iy = cy - 1; iy <= cy + 1; iy++) {
            for (int ix = cx - 1; ix <= cx + 1; ix++) {
                const uint32_t h = hash(wrap(ix, cells), wrap(iy, cells), wrap(iz, cells), cells);
                const float fx = static_cast<float>(ix) + unit(h) - px;
                const float fy = static_cast<float>(iy) + unit(h * 0x27D4EB2FU) - py;
                const float fz = static_cast<float>(iz) + unit(h * 0x165667B1U) - pz;
                best = std::min(best, fx * fx + fy * fy + fz * fz);
            }
        }
    }
    return 1.0F - std::min(std::sqrt(best), 1.0F);
}

float worley_octaves(float x, float y, float z, int cells) {
    return worley(x, y, z, cells) * 0.625F + worley(x, y, z, cells * 2) * 0.25F + worley(x, y, z, cells * 4) * 0.125F;
}

float fade(float t) { return t * t * t * (t * (t * 6.0F - 15.0F) + 10.0F); }

// Dot with one of the 12 cube-edge gradients.
float gradient(uint32_t bits, float x, float y, float z) {
    const uint32_t h = (bits >> 4) % 12;
    const float a = h < 8 ? x : y;
    const float b = h < 4 ? y : z;
    return ((h & 1) == 0 ? a : -a) + ((h & 2) == 0 ? b : -b);
}

// About -1 .. 1 on a lattice of `period` cells a side, wrapping over the unit tile.
float perlin(float x, float y, float z, int period) {
    const float px = x * static_cast<float>(period);
    const float py = y * static_cast<float>(period);
    const float pz = z * static_cast<float>(period);
    const int x0 = static_cast<int>(std::floor(px));
    const int y0 = static_cast<int>(std::floor(py));
    const int z0 = static_cast<int>(std::floor(pz));
    const float fx = px - static_cast<float>(x0);
    const float fy = py - static_cast<float>(y0);
    const float fz = pz - static_cast<float>(z0);
    const float u = fade(fx);
    const float v = fade(fy);
    const float w = fade(fz);
    float result = 0.0F;
    for (int c = 0; c < 8; c++) {
        const int ox = c & 1;
        const int oy = (c >> 1) & 1;
        const int oz = (c >> 2) & 1;
        const uint32_t h = hash(wrap(x0 + ox, period), wrap(y0 + oy, period), wrap(z0 + oz, period), period);
        const float g = gradient(h, fx - static_cast<float>(ox), fy - static_cast<float>(oy), fz - static_cast<float>(oz));
        result += g * (ox == 1 ? u : 1.0F - u) * (oy == 1 ? v : 1.0F - v) * (oz == 1 ? w : 1.0F - w);
    }
    return result;
}

// The Worley cells set the floor the Perlin noise rises from, then the gaps of cells half as large eat into it.
float perlin_worley(float x, float y, float z, int cells) {
    const float p = 0.5F + 0.5F * (perlin(x, y, z, cells) * 0.5F + perlin(x, y, z, cells * 2) * 0.3F
                                   + perlin(x, y, z, cells * 4) * 0.2F);
    const float pw = remap(clamp01(p), 0.0F, 1.0F, worley_octaves(x, y, z, cells), 1.0F);
    return pw - 0.4F * (1.0F - worley_octaves(x, y, z, cells * 2));
}

// Texels cut off at each end when a volume is stretched over the byte range.
constexpr float kClip = 0.01F;

template <typename Field>
void build(int size, const Field& field, uint8_t* out, size_t stride) {
    const auto n = static_cast<size_t>(size);
    std::vector<float> values(n * n * n);
    std::atomic<int> next{0};
    const auto work = [&] {
        for (int z = next++; z < size; z = next++) {
            const float fz = (static_cast<float>(z) + 0.5F) / static_cast<float>(size);
            float* at = values.data() + static_cast<size_t>(z) * n * n;
            for (int y = 0; y < size; y++) {
                const float fy = (static_cast<float>(y) + 0.5F) / static_cast<float>(size);
                for (int x = 0; x < size; x++) {
                    *at++ = field((static_cast<float>(x) + 0.5F) / static_cast<float>(size), fy, fz);
                }
            }
        }
    };
    std::vector<std::thread> helpers;
    const unsigned count = std::min(std::max(1U, std::thread::hardware_concurrency()), static_cast<unsigned>(size)) - 1;
    helpers.reserve(count);
    for (unsigned i = 0; i < count; i++) helpers.emplace_back(work);
    work();
    for (std::thread& t : helpers) t.join();
    std::vector<float> sorted = values;
    const auto last = static_cast<float>(sorted.size() - 1);
    const auto rank = [&](float share) {
        const auto at = sorted.begin() + static_cast<std::ptrdiff_t>(share * last);
        std::nth_element(sorted.begin(), at, sorted.end());
        return *at;
    };
    const float lo = rank(kClip);
    const float hi = rank(1.0F - kClip);
    for (size_t i = 0; i < values.size(); i++) {
        const double v = static_cast<double>(clamp01(remap(values[i], lo, hi, 0.0F, 1.0F)) * 255.0F);
        out[i * stride] = static_cast<uint8_t>(std::floor(v + 0.5));
    }
}

bool valid_size(int32_t size, int32_t largest) { return size >= 2 && size <= largest; }

template <typename F>
int32_t guarded(F&& f) {
    try {
        cenda::render::clear_error();
        return f();
    } catch (const std::exception& e) {
        return fail(MVI_ERR_STATE, e.what());
    }
}

}  // namespace

struct mvi_noise {
    mvi_noise_info info{};
};

extern "C" {

int32_t mvi_noise_shape(int32_t size, uint8_t* out) {
    return guarded([&] {
        if (!valid_size(size, MVI_NOISE_MAX_SIZE) || out == nullptr) return fail(MVI_ERR_ARG, "noise size out of range");
        build(size, [](float x, float y, float z) { return perlin_worley(x, y, z, 4); }, out, 2);
        build(size, [](float x, float y, float z) { return perlin_worley(x, y, z, 2); }, out + 1, 2);
        return static_cast<int32_t>(MVI_OK);
    });
}

int32_t mvi_noise_detail(int32_t size, uint8_t* out) {
    return guarded([&] {
        if (!valid_size(size, MVI_NOISE_MAX_SIZE) || out == nullptr) return fail(MVI_ERR_ARG, "noise size out of range");
        build(size, [](float x, float y, float z) { return worley_octaves(x, y, z, 4); }, out, 1);
        return static_cast<int32_t>(MVI_OK);
    });
}

int32_t mvi_noise_curl(int32_t size, float* out) {
    return guarded([&] {
        if (!valid_size(size, MVI_CURL_MAX_SIZE) || out == nullptr) return fail(MVI_ERR_ARG, "noise size out of range");
        const auto n = static_cast<size_t>(size);
        std::vector<float> psi(n * n);
        for (int j = 0; j < size; j++) {
            for (int i = 0; i < size; i++) {
                const float x = (static_cast<float>(i) + 0.5F) / static_cast<float>(size);
                const float z = (static_cast<float>(j) + 0.5F) / static_cast<float>(size);
                psi[static_cast<size_t>(j) * n + static_cast<size_t>(i)] =
                    perlin(x, 0.37F, z, 4) + 0.5F * perlin(x, 0.71F, z, 8);
            }
        }
        const auto at = [&](int i, int j) {
            return psi[static_cast<size_t>(wrap(j, size)) * n + static_cast<size_t>(wrap(i, size))];
        };
        float longest = 1e-6F;
        float* to = out;
        for (int j = 0; j < size; j++) {
            for (int i = 0; i < size; i++) {
                const float dx = at(i + 1, j) - at(i - 1, j);
                const float dz = at(i, j + 1) - at(i, j - 1);
                *to++ = dz;
                *to++ = -dx;
                longest = std::max(longest, std::sqrt(dx * dx + dz * dz));
            }
        }
        for (float* v = out; v != to; v++) *v /= longest;
        return static_cast<int32_t>(MVI_OK);
    });
}

mvi_noise* mvi_noise_create(int32_t shape_size, int32_t detail_size, int32_t curl_size) {
    try {
        cenda::render::clear_error();
        if (!cenda::render::require_gl()) return nullptr;
        const auto cube = [](int32_t n) { return static_cast<size_t>(std::max(n, 0)) * static_cast<size_t>(n) * static_cast<size_t>(n); };
        if (!valid_size(shape_size, MVI_NOISE_MAX_SIZE) || !valid_size(detail_size, MVI_NOISE_MAX_SIZE)
            || !valid_size(curl_size, MVI_CURL_MAX_SIZE)) {
            fail(MVI_ERR_ARG, "noise size out of range");
            return nullptr;
        }
        std::vector<uint8_t> shape(cube(shape_size) * 2);
        std::vector<uint8_t> detail(cube(detail_size));
        std::vector<float> curl(static_cast<size_t>(curl_size) * static_cast<size_t>(curl_size) * 2);
        if (mvi_noise_shape(shape_size, shape.data()) != MVI_OK || mvi_noise_detail(detail_size, detail.data()) != MVI_OK
            || mvi_noise_curl(curl_size, curl.data()) != MVI_OK) {
            return nullptr;
        }
        auto noise = std::make_unique<mvi_noise>();
        int64_t sum = 0;
        for (const uint8_t b : detail) sum += b;
        noise->info.detail_mean = static_cast<float>(sum) / (255.0F * static_cast<float>(detail.size()));

        const mason::StateGuard guard("volume noise create");
        const gl::Api& g = gl::api();
        const auto volume = [&g](gl::GLuint* name, int32_t size, gl::GLenum internal, gl::GLenum layout, const void* texels) {
            g.glGenTextures(1, name);
            g.glBindTexture(gl::TEXTURE_3D, *name);
            g.glTexImage3D(gl::TEXTURE_3D, 0, static_cast<gl::GLint>(internal), size, size, size, 0, layout,
                           gl::UNSIGNED_BYTE, texels);
            g.glGenerateMipmap(gl::TEXTURE_3D);
            g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::LINEAR_MIPMAP_LINEAR));
            g.glTexParameteri(gl::TEXTURE_3D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::LINEAR));
            for (const gl::GLenum axis : {gl::TEXTURE_WRAP_S, gl::TEXTURE_WRAP_T, gl::TEXTURE_WRAP_R}) {
                g.glTexParameteri(gl::TEXTURE_3D, axis, static_cast<gl::GLint>(gl::REPEAT));
            }
        };
        {
            const TextureScope scope(gl::TEXTURE_3D);
            volume(&noise->info.shape, shape_size, gl::RG8, gl::RG, shape.data());
            volume(&noise->info.detail, detail_size, gl::R8, gl::RED, detail.data());
        }
        {
            const TextureScope scope(gl::TEXTURE_2D);
            g.glGenTextures(1, &noise->info.curl);
            g.glBindTexture(gl::TEXTURE_2D, noise->info.curl);
            g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RG16F), curl_size, curl_size, 0, gl::RG, gl::FLOAT,
                           curl.data());
            for (const gl::GLenum filter : {gl::TEXTURE_MIN_FILTER, gl::TEXTURE_MAG_FILTER}) {
                g.glTexParameteri(gl::TEXTURE_2D, filter, static_cast<gl::GLint>(gl::LINEAR));
            }
            for (const gl::GLenum axis : {gl::TEXTURE_WRAP_S, gl::TEXTURE_WRAP_T}) {
                g.glTexParameteri(gl::TEXTURE_2D, axis, static_cast<gl::GLint>(gl::REPEAT));
            }
        }
        // A 3D mip chain adds a seventh.
        noise->info.gpu_bytes = static_cast<int64_t>((shape.size() + detail.size()) * 8 / 7 + curl.size() * 2);
        return noise.release();
    } catch (const std::exception& e) {
        fail(MVI_ERR_STATE, e.what());
        return nullptr;
    }
}

int32_t mvi_noise_get(const mvi_noise* noise, mvi_noise_info* out) {
    if (noise == nullptr || out == nullptr) return fail(MVI_ERR_ARG, "null noise");
    *out = noise->info;
    return MVI_OK;
}

void mvi_noise_destroy(mvi_noise* noise) {
    if (noise == nullptr) return;
    if (gl::loaded()) {
        const gl::GLuint names[3] = {noise->info.shape, noise->info.detail, noise->info.curl};
        gl::api().glDeleteTextures(3, names);
    }
    delete noise;
}

}  // extern "C"
