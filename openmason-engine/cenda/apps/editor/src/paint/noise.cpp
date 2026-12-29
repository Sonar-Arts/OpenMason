#include "paint/noise.hpp"

#include <algorithm>
#include <numbers>
#include <numeric>

namespace mason::editor::paint {
namespace {

// java.util.Random.
class Random {
public:
    explicit Random(std::int64_t seed) : state_((static_cast<std::uint64_t>(seed) ^ kStep) & kMask) {}
    int below(int bound) {
        std::int32_t r = next(31);
        const std::int32_t most = bound - 1;
        if ((bound & most) == 0) return static_cast<int>((static_cast<std::int64_t>(bound) * r) >> 31);
        for (std::int32_t u = r; static_cast<std::int64_t>(u) - (r = u % bound) + most > INT32_MAX; u = next(31)) {}
        return r;
    }
    float unit() { return static_cast<float>(next(24)) * 0x1.0p-24f; }

private:
    static constexpr std::uint64_t kStep = 0x5DEECE66DULL, kMask = (1ULL << 48) - 1;
    std::int32_t next(int bits) {
        state_ = (state_ * kStep + 0xBULL) & kMask;
        return static_cast<std::int32_t>(state_ >> (48 - bits));
    }
    std::uint64_t state_;
};

float mix(float a, float b, float t) { return a + t * (b - a); }

class Simplex final : public NoiseSource {
public:
    explicit Simplex(std::int64_t seed) {
        std::array<int, 256> p{};
        std::iota(p.begin(), p.end(), 0);
        Random random(seed);
        for (int i = 255; i > 0; --i) std::swap(p[static_cast<std::size_t>(i)], p[static_cast<std::size_t>(random.below(i + 1))]);
        for (std::size_t i = 0; i < order_.size(); ++i) order_[i] = p[i & 255];
    }
    float at(float x, float y) const override {
        const float root = static_cast<float>(std::numbers::sqrt3);
        const float skew = 0.5f * (root - 1.0f), back = (3.0f - root) / 6.0f;
        const float s = (x + y) * skew;
        const int i = floor(x + s), j = floor(y + s);
        const float t = static_cast<float>(i + j) * back;
        const float x0 = x - (static_cast<float>(i) - t), y0 = y - (static_cast<float>(j) - t);
        const int i1 = x0 > y0 ? 1 : 0, j1 = 1 - i1;
        const float x1 = x0 - static_cast<float>(i1) + back, y1 = y0 - static_cast<float>(j1) + back;
        const float x2 = x0 - 1.0f + 2.0f * back, y2 = y0 - 1.0f + 2.0f * back;
        const int ii = i & 255, jj = j & 255;
        const float n0 = corner(ii + of(jj), x0, y0), n1 = corner(ii + i1 + of(jj + j1), x1, y1), n2 = corner(ii + 1 + of(jj + 1), x2, y2);
        return (70.0f * (n0 + n1 + n2) + 1.0f) * 0.5f;
    }

private:
    static int floor(float v) {
        const int whole = static_cast<int>(v);
        return v < static_cast<float>(whole) ? whole - 1 : whole;
    }
    int of(int i) const { return order_[static_cast<std::size_t>(i)]; }
    float corner(int i, float x, float y) const {
        static constexpr int kSlopes[12][2] = {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}, {1, 0}, {-1, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0, 1}, {0, -1}};
        float t = 0.5f - x * x - y * y;
        if (t < 0) return 0.0f;
        const auto& g = kSlopes[of(i) % 12];
        t *= t;
        return t * t * (static_cast<float>(g[0]) * x + static_cast<float>(g[1]) * y);
    }
    std::array<int, 512> order_{};
};

class Value final : public NoiseSource {
public:
    explicit Value(std::int64_t seed) : grid_(kSize * kSize) {
        Random random(seed);
        for (float& v : grid_) v = random.unit();
    }
    float at(float x, float y) const override {
        const float low_x = std::floor(x), low_y = std::floor(y);
        const auto x0 = static_cast<std::size_t>(static_cast<int>(low_x) & (kSize - 1)), y0 = static_cast<std::size_t>(static_cast<int>(low_y) & (kSize - 1));
        const std::size_t x1 = (x0 + 1) & (kSize - 1), y1 = (y0 + 1) & (kSize - 1);
        const float u = eased(x - low_x), v = eased(y - low_y);
        return mix(mix(grid_[x0 * kSize + y0], grid_[x1 * kSize + y0], u), mix(grid_[x0 * kSize + y1], grid_[x1 * kSize + y1], u), v);
    }

private:
    static constexpr int kSize = 256;
    static float eased(float t) { return t * t * (3.0f - 2.0f * t); }
    std::vector<float> grid_;  // column by column
};

class White final : public NoiseSource {
public:
    explicit White(std::int64_t seed) : seed_(static_cast<std::uint64_t>(seed)) {}
    float at(float x, float y) const override {
        const auto cell = [](float v) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(static_cast<double>(v)))); };
        const std::uint64_t place = cell(x) << 32 | (cell(y) & 0xFFFFFFFFULL);
        return Random(static_cast<std::int64_t>(place ^ (seed_ * 0x9E3779B97F4A7C15ULL))).unit();
    }

private:
    std::uint64_t seed_;
};

}  // namespace

std::unique_ptr<const NoiseSource> NoiseSource::of(NoiseSettings::Kind kind, std::int64_t seed) {
    switch (kind) {
        case NoiseSettings::Kind::value: return std::make_unique<Value>(seed);
        case NoiseSettings::Kind::white: return std::make_unique<White>(seed);
        default: return std::make_unique<Simplex>(seed);
    }
}

float plain_noise(const NoiseSource& source, const NoiseSettings& s, int x, int y, int width, int height) {
    const float noise = source.at(static_cast<float>(x) * s.scale, static_cast<float>(y) * s.scale);
    if (!s.gradient) return noise;
    return mix(noise, (static_cast<float>(x) / static_cast<float>(width) + static_cast<float>(y) / static_cast<float>(height)) * 0.5f, 0.5f);
}

void apply_noise(const Surface& on, const NoiseSettings& wanted) {
    NoiseSettings s = wanted;
    s.strength = std::clamp(s.strength, 0.0f, 1.0f);
    s.scale = std::max(0.1f, s.scale);
    s.blur = std::clamp(s.blur, 0.0f, 1.0f);
    s.octaves = std::clamp(s.octaves, 1, 8);
    s.spread = std::clamp(s.spread, 0.0f, 1.0f);
    s.softness = std::clamp(s.softness, 0.0f, 1.0f);
    const auto source = NoiseSource::of(s.kind, s.seed);
    Pixels& pixels = on.pixels;
    const int width = pixels.width(), height = pixels.height();
    // Null: all of it. One that is empty lets nothing through here, though it would let a brush paint.
    const auto each = [&](const auto& what) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                if (!on.selection || on.selection->contains(x, y)) what(x, y, pixels.index(x, y));
            }
        }
    };
    std::vector<float> noise(pixels.all().size(), 0.5f);
    each([&](int x, int y, std::size_t i) { noise[i] = plain_noise(*source, s, x, y, width, height); });

    if (s.octaves > 1) {
        float loud = 1.0f, all = 1.0f, fine = 1.0f;
        for (int octave = 1; octave < s.octaves; ++octave) {
            loud *= 0.5f, all += loud, fine *= 2.0f;
            each([&](int x, int y, std::size_t i) {
                noise[i] += source->at(static_cast<float>(x) * s.scale * fine, static_cast<float>(y) * s.scale * fine) * loud;
            });
        }
        each([&](int, int, std::size_t i) { noise[i] /= all; });
    }
    if (s.spread != 0.5f) {
        float low = 1.0f, high = 0.0f;
        each([&](int, int, std::size_t i) { low = std::min(low, noise[i]), high = std::max(high, noise[i]); });
        const float range = high - low, middle = (low + high) * 0.5f;
        each([&](int, int, std::size_t i) {
            noise[i] = std::clamp(middle + (noise[i] - middle) / (range + 0.0001f) * s.spread * range, 0.0f, 1.0f);
        });
    }
    if (s.softness > 0.0f) {
        each([&](int, int, std::size_t i) {
            const float t = std::clamp(noise[i], 0.0f, 1.0f);
            noise[i] = mix(noise[i], t * t * (3.0f - 2.0f * t), s.softness);
        });
    }
    if (s.blur > 0.0f) {
        const int radius = static_cast<int>(std::ceil(s.blur * 5.0f));
        const std::vector<float> sharp = noise;
        each([&](int x, int y, std::size_t i) {
            float sum = 0;
            int count = 0;
            for (int ny = std::max(0, y - radius); ny <= std::min(height - 1, y + radius); ++ny) {
                for (int nx = std::max(0, x - radius); nx <= std::min(width - 1, x + radius); ++nx) sum += sharp[pixels.index(nx, ny)], ++count;
            }
            noise[i] = sum / static_cast<float>(count);
        });
    }
    each([&](int x, int y, std::size_t i) {
        const Color c = pixels.at(i);
        const float add = (noise[i] * 2.0f - 1.0f) * s.strength * 255.0f;
        const auto to = [&](int v) { return std::clamp(static_cast<int>(static_cast<float>(v) + add), 0, 255); };
        on.put(x, y, pack(to(red(c)), to(green(c)), to(blue(c)), alpha(c)));
    });
}

}  // namespace mason::editor::paint
