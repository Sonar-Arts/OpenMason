#include "agent/winding_report.hpp"

#include "agent/args.hpp"
#include "agent/json_text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace mason::editor::agent {

namespace {

constexpr std::array<std::string_view, 6> kReasons{"", "no_faces", "non_manifold", "open_mesh", "zero_volume", "too_large"};

std::int32_t size32(std::size_t n) { return static_cast<std::int32_t>(n); }

float rounded(float v, float steps) {  // Math.round, which goes up from the middle and ends with the integers
    const double whole = std::floor(static_cast<double>(v * steps) + 0.5);
    constexpr double most = std::numeric_limits<std::int32_t>::max();
    return static_cast<float>(std::isnan(whole) ? 0 : std::clamp(whole, -most - 1, most)) / steps;
}

std::vector<int> ids_of(const WindingReport& r, bool (*which)(const WindingReport::Face&)) {
    std::vector<int> out;
    for (const auto& f : r.faces) {
        if (which(f)) out.push_back(f.face);
    }
    return out;
}
std::vector<int> inverted(const WindingReport& r) { return ids_of(r, [](const auto& f) { return f.orientation == MED_INWARD && !f.degenerate; }); }
std::vector<int> degenerate(const WindingReport& r) { return ids_of(r, [](const auto& f) { return f.degenerate; }); }
std::vector<int> bent(const WindingReport& r) { return ids_of(r, [](const auto& f) { return f.bent; }); }
std::vector<int> broken(const WindingReport& r) { return ids_of(r, [](const auto& f) { return f.broken; }); }

std::string first_of(const std::vector<int>& ids) {
    constexpr std::size_t kMost = 8;
    std::string out = "[";
    for (std::size_t i = 0; i < std::min(ids.size(), kMost); ++i) out += (i ? ", " : "") + std::to_string(ids[i]);
    if (ids.size() > kMost) out += ", …+" + std::to_string(ids.size() - kMost);
    return out + "]";
}

void hint(const WindingReport& r, Array& out) {
    const std::string part = "part '" + r.part + "': ";
    if (const auto ids = inverted(r); !ids.empty()) {
        out.push_back(part + std::to_string(ids.size()) + " face(s) wind inward " + first_of(ids) +
                      " — reverse those loops (script: replace each face loop with its reverse) or re-export from the source model");
    }
    if (const auto ids = broken(r); !ids.empty()) {
        out.push_back(part + "face-id contract violated " + first_of(ids) +
                      " — one face id must map to one triangulated simple polygon; split the offending id(s) into one id per polygon");
    }
    if (const auto ids = degenerate(r); !ids.empty()) {
        out.push_back(part + std::to_string(ids.size()) + " degenerate face(s) " + first_of(ids) + " — near-zero area; delete or rebuild them");
    }
    if (r.reason != MED_SOLID && r.reason != MED_NO_FACES) {
        out.push_back(part + "orientation is informational only (" + std::string(kReasons.at(static_cast<std::size_t>(r.reason))) +
                      ") — open or flat geometry has no defined outward side");
    }
}

}  // namespace

const WindingReport::Face* WindingReport::find(int face) const {
    const auto at = std::ranges::lower_bound(faces, face, {}, &Face::face);
    return at == faces.end() || at->face != face ? nullptr : &*at;
}

std::string WindingReport::status() const {
    if (mixed()) return "mixed";
    if (inward > 0) return "inverted";
    return reason == MED_SOLID ? "ok" : std::string(kReasons.at(static_cast<std::size_t>(reason)));
}

Polygons polygons_of(const std::string& name, const Soup& soup) {
    Polygons out;
    out.mesh.reset(med_create(0));
    if (!out.mesh) throw std::runtime_error(med_last_error());
    WindingReport& r = out.winding;
    r.part = name;
    std::set<int> bad, gone;
    if (soup.positions.size() >= 9 && soup.indices.size() >= 3) {
        const auto vertices = size32(soup.positions.size() / 3);
        const bool faces = !soup.triangle_faces.empty(), uvs = !soup.uvs.empty();
        if (med_import(out.mesh.get(), soup.positions.data(), vertices, uvs ? soup.uvs.data() : nullptr, uvs ? size32(soup.uvs.size() / 2) : 0, soup.indices.data(),
                       size32(soup.indices.size()), faces ? soup.triangle_faces.data() : nullptr, faces ? size32(soup.triangle_faces.size()) : 0) < MED_NONE) {
            throw std::runtime_error(med_last_error());
        }
        const std::int32_t* warnings = nullptr;
        const std::int64_t n = med_results(out.mesh.get(), &warnings);
        for (std::int64_t i = 0; i + 2 < n; i += 3) {
            if (warnings[i] == CO_MESH_WARN_BOUNDARY_WALK_FAILED) bad.insert(warnings[i + 1]);
            if (warnings[i] == CO_MESH_WARN_DEGENERATE_FACE) gone.insert(warnings[i + 1]);
        }
    }
    med_winding w{};
    if (med_analyze_winding(out.mesh.get(), &w) < MED_NONE) throw std::runtime_error(med_last_error());
    for (std::int32_t i = 0; i < w.face_count; ++i) {
        const med_face_winding& f = w.faces[i];
        r.faces.push_back({f.face, f.orientation, f.method, std::to_array(f.normal), f.area, f.degenerate != 0, f.non_planar != 0, bad.contains(f.face)});
    }
    // Faces without area that did not make it into the mesh.
    for (const int face : gone) r.faces.push_back({.face = face, .degenerate = true, .broken = bad.contains(face)});
    std::ranges::stable_sort(r.faces, {}, &WindingReport::Face::face);
    for (const auto& f : r.faces) {
        if (!f.degenerate) ++(f.orientation == MED_OUTWARD ? r.outward : f.orientation == MED_INWARD ? r.inward : r.unknown);
    }
    r.closed = w.closed != 0, r.volume = w.volume, r.reason = w.reason;
    return out;
}

std::string_view orientation_name(int orientation) { return orientation == MED_OUTWARD ? "outward" : orientation == MED_INWARD ? "inward" : "indeterminate"; }

std::string_view method_name(int method) {
    constexpr std::array<std::string_view, 4> names{"none", "parity", "centroid_dot", "bbox_flush"};
    return names.at(static_cast<std::size_t>(method));
}

Value winding_json(std::span<const WindingReport> reports) {
    Array parts, hints;
    std::size_t turned = 0, flat = 0, wrong = 0;
    int unknown = 0;
    for (const WindingReport& r : reports) {
        Fields row;
        row.add("part", r.part).add("faces", static_cast<int>(r.faces.size())).add("outward", r.outward).add("inward", r.inward).add("indeterminate", r.unknown);
        row.add("mixedWinding", r.mixed()).add("closed", r.closed).add("signedVolume", round4(r.volume));
        if (r.reason != MED_SOLID) row.add("reason", kReasons.at(static_cast<std::size_t>(r.reason)));
        const auto ids = [&](const char* key, const std::vector<int>& which) {
            if (!which.empty()) row.add(key, Array(which.begin(), which.end()));
            return which.size();
        };
        turned += ids("inverted", inverted(r)), flat += ids("degenerate", degenerate(r));
        ids("nonPlanar", bent(r));
        wrong += ids("contractViolations", broken(r));
        unknown += r.unknown;
        parts.push_back(row);
        hint(r, hints);
    }
    Fields out;
    out.add("status", turned + flat + wrong > 0 ? "errors" : unknown > 0 ? "warnings" : "ok");
    const int count = static_cast<int>(parts.size());
    out.add("parts", std::move(parts));
    out.add("totals", Object{{"parts", count}, {"inverted", static_cast<int>(turned)}, {"degenerate", static_cast<int>(flat)},
                             {"contractViolations", static_cast<int>(wrong)}, {"indeterminate", unknown}});
    if (!hints.empty()) out.add("hints", std::move(hints));
    return out;
}

Value round3(std::span<const float> numbers) {
    Array out;
    for (const float n : numbers) out.push_back(exact(rounded(n, 1000)));
    return out;
}
Value round4(float number) { return exact(rounded(number, 10000)); }

}  // namespace mason::editor::agent
