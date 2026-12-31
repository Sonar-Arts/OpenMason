#include "plan.hpp"

#include <algorithm>
#include <unordered_map>

using namespace mason::model_draw;

void mmd_plan::Merged::add(int32_t material, int32_t first, int32_t count) {
    if (count == 0) return;
    if (out_.size() > from_) {
        mmd_batch& last = out_.back();
        if (last.material == material && int64_t{last.first} + last.count == first) {
            last.count += count;
            return;
        }
    }
    out_.push_back(mmd_batch{material, first, count});
}

namespace {

using List = mmd_plan::List;

// `from` cut down to the visible index ranges (sorted, disjoint).
List cut(const List& from, const std::vector<co_mask_range>& visible) {
    List out;
    out.starts.push_back(0);
    for (size_t p = 0; p + 1 < from.starts.size(); p++) {
        mmd_plan::Merged merged(out.batches);
        for (int32_t i = from.starts[p]; i < from.starts[p + 1]; i++) {
            const mmd_batch& b = from.batches[static_cast<size_t>(i)];
            const int32_t end = b.first + b.count;
            auto r = std::partition_point(visible.begin(), visible.end(),
                                          [&](const co_mask_range& v) { return v.first + v.count <= b.first; });
            for (; r != visible.end() && r->first < end; ++r) {
                const int32_t from_index = std::max(b.first, r->first);
                const int32_t to_index = std::min(end, r->first + r->count);
                if (to_index > from_index) merged.add(b.material, from_index, to_index - from_index);
            }
        }
        out.starts.push_back(static_cast<int32_t>(out.batches.size()));
    }
    return out;
}

// The groups' bits; names the model lacks are ignored.
bool bits_of(const co_mask_plan* mask, const char* const* names, int32_t count, std::vector<uint64_t>& out) {
    co_mask_info info;
    if (co_mask_plan_info(mask, &info) != 0) return false;
    out.assign(static_cast<size_t>(info.group_count + 63) / 64, 0);
    for (int32_t i = 0; i < count; i++) {
        const int32_t g = names[i] != nullptr ? co_mask_group_find(mask, names[i]) : -1;
        if (g >= 0) out[static_cast<size_t>(g) / 64] |= uint64_t{1} << (g % 64);
    }
    return true;
}

template <typename T>
int32_t copy_out(const T* from, size_t count, T* out, int32_t capacity) {
    if (out != nullptr && capacity > 0) std::copy_n(from, std::min(count, static_cast<size_t>(capacity)), out);
    return static_cast<int32_t>(count);
}

}  // namespace

extern "C" {

mmd_plan* mmd_plan_create(const mmd_face* faces, int32_t face_count, int32_t part_count, int32_t index_count,
                          const co_mask_plan* mask) {
    if (face_count < 0 || part_count < 0 || index_count < 0 || (face_count > 0 && faces == nullptr)) {
        fail(MMD_ERR_ARG, "no faces, or a negative count");
        return nullptr;
    }
    int32_t part = 0;
    for (int32_t i = 0; i < face_count; i++) {
        const mmd_face& f = faces[i];
        if (f.part < part || f.part >= part_count) {
            fail(MMD_ERR_ARG, "face " + std::to_string(i) + ": parts must go up and stay below the part count");
            return nullptr;
        }
        part = f.part;
        if (f.first < 0 || f.count < 0 || int64_t{f.first} + f.count > index_count) {
            fail(MMD_ERR_ARG, "face " + std::to_string(i) + ": index range outside the mesh");
            return nullptr;
        }
    }
    mmd_plan* plan = nullptr;
    contained([&] {
        auto made = std::make_unique<mmd_plan>();
        made->part_count = part_count;
        made->mask = mask;
        mmd_plan::View everything;
        int32_t at = 0;
        everything.lit.starts.push_back(0);
        everything.all.starts.push_back(0);
        for (int32_t p = 0; p < part_count; p++) {
            mmd_plan::Merged lit(everything.lit.batches);
            mmd_plan::Merged all(everything.all.batches);
            for (; at < face_count && faces[at].part == p; at++) {
                const mmd_face& f = faces[at];
                all.add(0, f.first, f.count);
                if (f.lit == 0 || f.count == 0) continue;
                lit.add(f.material, f.first, f.count);
                made->materials.push_back(f.material);
            }
            everything.lit.starts.push_back(static_cast<int32_t>(everything.lit.batches.size()));
            everything.all.starts.push_back(static_cast<int32_t>(everything.all.batches.size()));
        }
        std::sort(made->materials.begin(), made->materials.end());
        made->materials.erase(std::unique(made->materials.begin(), made->materials.end()), made->materials.end());
        made->views.push_back(std::move(everything));
        plan = made.release();
        return MMD_OK;
    });
    return plan;
}

mmd_plan* mmd_plan_model(const mml_model* model) {
    mml_mesh m;
    if (mml_mesh_get(model, &m) != 0) {
        fail(MMD_ERR_ARG, "null model");
        return nullptr;
    }
    mmd_plan* plan = nullptr;
    contained([&] {
        std::vector<mmd_face> faces;
        faces.reserve(static_cast<size_t>(m.face_count));
        for (int32_t i = 0; i < m.face_count; i++) {
            const mml_face& f = m.faces[i];
            faces.push_back(mmd_face{f.part, f.material, f.first, f.count, f.lit});
        }
        plan = mmd_plan_create(faces.data(), m.face_count, m.part_count, m.index_count, mml_groups(model));
        return MMD_OK;
    });
    return plan;
}

mmd_plan* mmd_plan_sorted(const int32_t* materials, int32_t triangle_count, const co_mask_plan* mask, int32_t* order_out) {
    if (triangle_count < 0 || triangle_count > INT32_MAX / 3
        || (triangle_count > 0 && (materials == nullptr || order_out == nullptr))) {
        fail(MMD_ERR_ARG, "no triangles, or too many");
        return nullptr;
    }
    mmd_plan* plan = nullptr;
    contained([&] {
        std::vector<mmd_face> groups;  // in order of first appearance
        std::unordered_map<int32_t, size_t> group_of;
        for (int32_t t = 0; t < triangle_count; t++) {
            const auto [at, added] = group_of.emplace(materials[t], groups.size());
            if (added) groups.push_back(mmd_face{0, materials[t], 0, 0, 1});
            groups[at->second].count += 3;
        }
        int32_t first = 0;
        std::vector<int32_t> next;
        for (mmd_face& g : groups) {
            g.first = first;
            next.push_back(first / 3);
            first += g.count;
        }
        for (int32_t t = 0; t < triangle_count; t++) order_out[next[group_of.at(materials[t])]++] = t;
        plan = mmd_plan_create(groups.data(), static_cast<int32_t>(groups.size()), 1, first, mask);
        return MMD_OK;
    });
    return plan;
}

void mmd_plan_destroy(mmd_plan* plan) { delete plan; }

int32_t mmd_plan_parts(const mmd_plan* plan) {
    return plan == nullptr ? fail(MMD_ERR_ARG, "null plan") : plan->part_count;
}

int32_t mmd_plan_mask(mmd_plan* plan, const char* const* hidden, int32_t hidden_count, const char* const* kept,
                      int32_t kept_count) {
    if (plan == nullptr || hidden_count < 0 || kept_count < 0 || (hidden_count > 0 && hidden == nullptr)
        || (kept_count > 0 && kept == nullptr)) {
        return fail(MMD_ERR_ARG, "null plan or names");
    }
    if (plan->mask == nullptr || (hidden_count == 0 && kept_count == 0)) return 0;
    return contained([&] {
        mmd_plan::View view;
        if (!bits_of(plan->mask, hidden, hidden_count, view.hidden) || !bits_of(plan->mask, kept, kept_count, view.kept)) {
            return fail(MMD_ERR_ARG, std::string("the vertex groups: ") + co_last_error());
        }
        for (size_t v = 1; v < plan->views.size(); v++) {
            if (plan->views[v].hidden == view.hidden && plan->views[v].kept == view.kept) return static_cast<int32_t>(v);
        }
        const auto words = static_cast<int32_t>(view.hidden.size());
        const int32_t n = co_mask_ranges(plan->mask, view.hidden.data(), words, view.kept.data(), words, 0, nullptr, 0);
        if (n < 0) return fail(MMD_ERR_ARG, std::string("the vertex groups: ") + co_last_error());
        std::vector<co_mask_range> visible(static_cast<size_t>(n));
        if (n > 0) co_mask_ranges(plan->mask, view.hidden.data(), words, view.kept.data(), words, 0, visible.data(), n);
        view.lit = cut(plan->views[0].lit, visible);
        view.all = cut(plan->views[0].all, visible);
        plan->views.push_back(std::move(view));
        return static_cast<int32_t>(plan->views.size()) - 1;
    });
}

int32_t mmd_plan_batches(const mmd_plan* plan, int32_t mask, int32_t part, int32_t lit, mmd_batch* out, int32_t capacity) {
    if (plan == nullptr || !plan->has_view(mask)) return fail(MMD_ERR_ARG, "null plan, or no such mask");
    if (part < 0 || part >= plan->part_count) return 0;
    const mmd_plan::View& view = plan->views[static_cast<size_t>(mask)];
    const List& list = lit != 0 ? view.lit : view.all;
    const int32_t from = list.starts[static_cast<size_t>(part)];
    return copy_out(list.batches.data() + from, static_cast<size_t>(list.starts[static_cast<size_t>(part) + 1] - from), out,
                    capacity);
}

int32_t mmd_plan_materials(const mmd_plan* plan, int32_t* out, int32_t capacity) {
    if (plan == nullptr) return fail(MMD_ERR_ARG, "null plan");
    return copy_out(plan->materials.data(), plan->materials.size(), out, capacity);
}

int32_t mmd_plan_ranges(const mmd_plan* plan, int32_t mask, const uint64_t* parts, int32_t part_words, int32_t* out,
                        int32_t capacity) {
    if (plan == nullptr || !plan->has_view(mask) || part_words < 0) return fail(MMD_ERR_ARG, "null plan, or no such mask");
    return contained([&] {
        const List& list = plan->views[static_cast<size_t>(mask)].all;
        std::vector<mmd_batch> merged_batches;
        mmd_plan::Merged merged(merged_batches);
        for (int32_t p = 0; p < plan->part_count; p++) {
            if (!part_draws(parts, part_words, p)) continue;
            for (int32_t i = list.starts[static_cast<size_t>(p)]; i < list.starts[static_cast<size_t>(p) + 1]; i++) {
                const mmd_batch& b = list.batches[static_cast<size_t>(i)];
                merged.add(0, b.first, b.count);
            }
        }
        for (size_t i = 0; out != nullptr && i < merged_batches.size() && i < static_cast<size_t>(std::max(capacity, 0)); i++) {
            out[i * 2] = merged_batches[i].first;
            out[i * 2 + 1] = merged_batches[i].count;
        }
        return static_cast<int32_t>(merged_batches.size());
    });
}

}  // extern "C"
