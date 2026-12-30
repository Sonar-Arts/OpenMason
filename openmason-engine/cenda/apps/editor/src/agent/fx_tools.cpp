#include "agent/args.hpp"
#include "agent/fx_documents.hpp"
#include "agent/fx_simulation.hpp"
#include "agent/ui_picture.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mason::editor::agent {

namespace {

constexpr float kView = 55 * std::numbers::pi_v<float> / 180;  // how much the camera sees, each way
constexpr int kLeastSize = 128, kMostSize = 1024, kUsualSize = 512;

std::optional<float> real_of(const Value& args, std::string_view key) {
    const auto n = number_of(args, key);
    return n ? std::optional(static_cast<float>(*n)) : std::nullopt;
}

// What is not said is chosen so that all particles are in the picture.
FxDesk::Shot framed(mfx_system* particles, const Value& args, const std::array<double, 3>& at) {
    FxDesk::Shot shot;
    shot.yaw = real_of(args, "yaw").value_or(shot.yaw);
    shot.pitch = real_of(args, "pitch").value_or(shot.pitch);
    const fx::FxBox box = fx::bounds_of(particles).value_or(fx::FxBox{{at[0] - 0.5, at[1], at[2] - 0.5}, {at[0] + 0.5, at[1] + 1, at[2] + 0.5}});
    double radius = 0.5;
    for (std::size_t c = 0; c < 3; ++c) {
        shot.target[c] = static_cast<float>((box.low[c] + box.high[c]) / 2);
        radius = std::max(radius, (box.high[c] - box.low[c]) / 2);
    }
    if (const auto target = floats_of(args, "target")) std::ranges::copy(*target, shot.target.begin());
    shot.distance = real_of(args, "distance").value_or(static_cast<float>(std::min(200.0, radius / std::tan(static_cast<double>(kView / 2)) * 1.35 + 0.5)));
    return shot;
}

Reply capture(MainThread& main, FxDesk* desk, const FxDocuments& documents, const Value& args) {
    const auto document = documents.document(args);
    if (const auto target = floats_of(args, "target"); target && target->size() != 3) throw Refusal("'target' must be [x, y, z]");
    const FxRunOptions options = FxRunOptions::of(args, 1);
    if (!desk) throw Refusal("fx_capture needs the editor's GL context (run Open Mason with its window); fx_simulate works headlessly");
    const FxRun run = run_fx(*document, options);
    FxDesk::Shot shot = framed(run.particles.get(), args, options.at);
    shot.size = std::clamp(int_or(args, "size", kUsualSize), kLeastSize, kMostSize);
    shot.floor = options.floor == 0.f;
    std::vector<std::string> missing;
    const cenda::omformat::RgbaImage image = main.run([&] { return desk->picture(run.particles, document, shot, missing); });

    const auto near = [](float v) { return thousandths(static_cast<double>(v)); };
    Fields out;
    out.add("id", document->system.name).add("t", run.report["seconds"]);
    mfx_system_info now{};
    if (mfx_system_get(run.particles.get(), &now) != MFX_OK) throw std::runtime_error(mfx_last_error());
    out.add("live", now.live);
    out.add("camera", Object{{"yaw", near(shot.yaw)}, {"pitch", near(shot.pitch)}, {"distance", near(shot.distance)},
                             {"target", Array{near(shot.target[0]), near(shot.target[1]), near(shot.target[2])}}});
    if (!missing.empty()) out.add("missingSprites", Array(missing.begin(), missing.end()));
    out.add("warnings", run.report["warnings"]);
    return {picture_of(image), out};
}

}  // namespace

ToolGroup fx_tools(const Services& s) {
    ToolGroup g = contract_group("particles");
    const auto documents = std::make_shared<FxDocuments>(s);
    g.handle("fx_presets", [documents](const Value&) { return documents->presets(); });
    g.handle("fx_new", [documents](const Value& a) { return documents->create(a); });
    g.handle("fx_open", [documents](const Value& a) { return documents->open(a); });
    g.handle("fx_documents", [documents](const Value&) { return documents->documents(); });
    g.handle("fx_get", [documents](const Value& a) { return documents->get(a); });
    g.handle("fx_set", [documents](const Value& a) { return documents->set(a); });
    g.handle("fx_sprite", [documents](const Value& a) { return documents->sprite(a); });
    g.handle("fx_undo", [documents](const Value& a) { return documents->undo(a); });
    g.handle("fx_simulate", [documents](const Value& a) -> Reply {
        const auto document = documents->document(a);
        return run_fx(*document, FxRunOptions::of(a, 3)).report;
    });
    g.handle("fx_capture", [documents, &main = s.main, desk = s.fx](const Value& a) { return capture(main, desk, *documents, a); });
    g.handle("fx_save", [documents](const Value& a) { return documents->save(a); });
    g.handle("fx_export", [documents](const Value& a) { return documents->export_document(a); });
    g.handle("fx_close", [documents](const Value& a) { return documents->close(a); });
    return g;
}

}  // namespace mason::editor::agent
