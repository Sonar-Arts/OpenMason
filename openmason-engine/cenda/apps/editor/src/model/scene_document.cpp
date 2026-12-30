#include "model/scene_document.hpp"

#include "core/log.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <random>
#include <stdexcept>
#include <utility>

namespace mason::editor {

namespace {

constexpr float kBeside = 1;  // how far a duplicate is from what it is one of
constexpr const char* kFolder = "Scenes";

std::span<const std::byte> bytes_of(std::string_view s) { return std::as_bytes(std::span(s)); }
std::string text_of(std::span<const std::byte> b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

// As java.util.UUID: random, version 4.
std::string new_id() {
    static thread_local std::mt19937_64 random{std::random_device{}()};
    const std::uint64_t a = (random() & ~std::uint64_t{0xF000}) | 0x4000, b = (random() & ~(std::uint64_t{3} << 62)) | std::uint64_t{1} << 63;
    return std::format("{:08x}-{:04x}-{:04x}-{:04x}-{:012x}", a >> 32, (a >> 16) & 0xFFFF, a & 0xFFFF, b >> 48, b & 0xFFFFFFFFFFFF);
}

std::string trimmed(std::string_view s) {
    const auto first = std::ranges::find_if(s, [](unsigned char c) { return c > ' '; });
    const auto last = std::find_if(s.rbegin(), s.rend(), [](unsigned char c) { return c > ' '; }).base();
    return first < last ? std::string(first, last) : std::string();
}

std::string without_extension(const std::string& name) { return lower(name).ends_with(".omo") ? name.substr(0, name.size() - 4) : name; }

// Near enough to be no edit.
bool alike(const omsc::Transform& a, const omsc::Transform& b) {
    const auto near = [](const std::array<float, 3>& x, const std::array<float, 3>& y) {
        return std::ranges::equal(x, y, [](float p, float q) { return p == q || std::abs(p - q) <= 1e-6f; });
    };
    return near(a.position, b.position) && near(a.rotation, b.rotation) && near(a.scale, b.scale);
}

}  // namespace

Transform transform_of(const omsc::Transform& t) { return {t.position, t.rotation, t.scale}; }
omsc::Transform transform_of(const Transform& t) { return {t.position, t.rotation, t.scale}; }

const char* name_of(SceneModel::From from) {
    switch (from) {
        case SceneModel::From::file: return "REFERENCED";
        case SceneModel::From::changed_file: return "REFERENCED_MODIFIED";
        case SceneModel::From::copy: return "EMBEDDED_FALLBACK";
        default: return "MISSING";
    }
}

// ---- Models ---------------------------------------------------------------------------------------------------------------------------

std::shared_ptr<const ModelAsset> ModelShelf::model(std::string_view omo) {
    std::erase_if(models_, [](const auto& m) { return m.second.expired(); });
    const std::string sum = omsc::checksum(bytes_of(omo));
    auto& kept = models_[sum];
    if (auto there = kept.lock()) return there;
    auto made = std::make_shared<const ModelAsset>(load_model(omo, Bare::yes));
    kept = made;
    return made;
}

std::size_t ModelShelf::size() const {
    return static_cast<std::size_t>(std::ranges::count_if(models_, [](const auto& m) { return !m.second.expired(); }));
}

void SceneDocument::resolve(SceneModel& m) const {
    if (const fs::path file = m.stored ? project_.resolve(*m.stored) : fs::path(); !file.empty()) {
        std::error_code ec;
        const auto there = fs::is_regular_file(file, ec) ? read_file(file) : std::nullopt;
        if (there) {
            try {
                m.asset = shelf_->model(*there);
                m.file = file;
                m.from = m.checksum.empty() || lower(m.checksum) == omsc::checksum(bytes_of(*there)) ? SceneModel::From::file : SceneModel::From::changed_file;
                m.copy = std::make_shared<const std::string>(*there);
                return;
            } catch (const std::exception& e) {
                log_warning("{} is not used, but the scene's own copy: {}", to_utf8(file), e.what());
            }
        }
    }
    m.file.clear();
    if (m.copy && !m.copy->empty()) {
        try {
            m.asset = shelf_->model(*m.copy);
            m.from = SceneModel::From::copy;
            return;
        } catch (const std::exception& e) {
            log_warning("The scene's copy of {} cannot be read: {}", m.source_name, e.what());
        }
    }
    m.asset = nullptr;
    m.from = SceneModel::From::nowhere;
}

// ---- Reading and writing ----------------------------------------------------------------------------------------------------------------

SceneDocument::SceneDocument(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf)
    : Document(std::string(omsc::kUntitled)), project_(project), shelf_(std::move(shelf)) {
    kept_.document.created = timestamp_now();
}

SceneDocument::SceneDocument(const ProjectSession& project, std::shared_ptr<ModelShelf> shelf, const fs::path& file)
    : Document(to_utf8(file.stem())), project_(project), shelf_(std::move(shelf)) {
    const std::string archive = read(file);
    kept_ = omsc::read(bytes_of(archive));
    scene_name_ = kept_.document.name;
    warnings_ = kept_.warnings;
    for (const omsc::ModelRef& r : kept_.document.models) {
        SceneModel m;
        m.id = r.id;
        m.source_name = r.source_name.value_or(r.id);
        m.stored = r.path;
        m.checksum = r.checksum;
        if (const auto copy = kept_.models.find(r.id); copy != kept_.models.end()) m.copy = std::make_shared<const std::string>(text_of(copy->second));
        resolve(m);
        models_.push_back(std::move(m));
    }
    instances_ = std::move(kept_.document.instances);
    kept_.document.instances.clear();
    kept_.models.clear();
}

std::string SceneDocument::bytes() const {
    omsc::Scene out;
    out.document = kept_.document;
    out.unknown = kept_.unknown;
    omsc::Document& d = out.document;
    d.name = scene_name_;
    d.saved = timestamp_now();
    if (!d.created) d.created = d.saved;
    d.models.clear();
    for (const SceneModel& m : models_) {
        // The file again, so that the copy is what the file is now.
        auto bytes = m.file.empty() ? std::nullopt : read_file(m.file);
        if (!bytes && m.copy) bytes = *m.copy;
        const omsc::ModelRef* const was = kept_.document.model(m.id);
        omsc::ModelRef r;
        if (was) r = *was;
        r.id = m.id;
        r.path = m.file.empty() ? m.stored : std::optional(project_.is_open() ? project_.relative(m.file) : to_utf8(m.file));
        r.source_name = m.source_name;
        d.models.push_back(std::move(r));
        if (bytes) {
            const auto data = bytes_of(*bytes);
            out.models[m.id] = {data.begin(), data.end()};
        }
    }
    d.instances.clear();
    for (const SceneInstance* i : placed()) d.instances.push_back(*i);
    for (const SceneInstance* i : missing()) d.instances.push_back(*i);
    put_view(d);
    return text_of(omsc::write(out));
}

fs::path SceneDocument::folder_in(const fs::path& project) { return project / kFolder; }

fs::path SceneDocument::new_file() const {
    if (!project_.is_open()) return {};
    const fs::path folder = folder_in(project_.root());
    const std::string name = safe_file_name(scene_name_);
    fs::path to = folder / from_utf8(name + std::string(kExtension));
    std::error_code ec;
    for (int n = 2; fs::exists(to, ec) && n < 10'000; ++n) to = folder / from_utf8(std::format("{} {}{}", name, n, kExtension));
    return to;
}

SaveResult SceneDocument::save(bool over, std::string* error) {
    if (path().empty()) {
        const fs::path to = new_file();
        if (to.empty()) return SaveResult::nowhere;
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        return save_as(to, error);
    }
    const SaveResult r = Document::save(over, error);
    if (r == SaveResult::saved) touched_ = false;
    return r;
}

SaveResult SceneDocument::save_as(const fs::path& file, std::string* error) {
    const SaveResult r = Document::save_as(file, error);
    if (r != SaveResult::saved) return r;
    touched_ = false;
    scene_name_ = to_utf8(path().stem());  // after the file was written, as in the Java editor: that has the name from before
    return r;
}

// ---- What there is ----------------------------------------------------------------------------------------------------------------------

const SceneModel* SceneDocument::model(std::string_view id) const {
    const auto it = std::ranges::find(models_, id, &SceneModel::id);
    return it == models_.end() ? nullptr : &*it;
}

const SceneInstance* SceneDocument::instance(std::string_view id) const {
    const auto it = std::ranges::find(instances_, id, &SceneInstance::id);
    return it == instances_.end() ? nullptr : &*it;
}

SceneInstance* SceneDocument::find(std::string_view id) { return const_cast<SceneInstance*>(std::as_const(*this).instance(id)); }

bool SceneDocument::is_missing(const SceneInstance& i) const {
    const SceneModel* const m = model_of(i);
    return !m || !m->asset;
}

std::vector<const SceneInstance*> SceneDocument::placed() const {
    std::vector<const SceneInstance*> out;
    for (const SceneInstance& i : instances_) {
        if (!is_missing(i)) out.push_back(&i);
    }
    return out;
}

std::vector<const SceneInstance*> SceneDocument::missing() const {
    std::vector<const SceneInstance*> out;
    for (const SceneInstance& i : instances_) {
        if (is_missing(i)) out.push_back(&i);
    }
    return out;
}

// ---- Edits ------------------------------------------------------------------------------------------------------------------------------

void SceneDocument::push(std::string label, Instances before) {
    changed();
    const auto put = [this](const Instances& to) {
        return [this, to] {
            instances_ = to;
            changed();
        };
    };
    static_cast<StepHistory&>(*history_).push({std::move(label), put(before), put(instances_), {}});
}

std::string SceneDocument::free_name(const std::string& wanted) const {
    const std::string base = trimmed(wanted).empty() ? "Instance" : wanted;
    const auto shown = placed();
    const auto taken = [&](const std::string& name) { return std::ranges::contains(shown, name, [](const SceneInstance* i) { return i->name; }); };
    if (!taken(base)) return base;
    for (int n = 2; n < 10'000; ++n) {
        if (std::string name = base + " " + std::to_string(n); !taken(name)) return name;
    }
    return base;
}

std::string SceneDocument::add_model(const fs::path& omo) {
    auto bytes = read_file(omo);
    if (!bytes) throw std::runtime_error("cannot be read");
    SceneModel m;
    m.asset = shelf_->model(*bytes);
    m.id = new_id();
    m.source_name = to_utf8(omo.filename());
    m.file = normalized(omo);
    m.stored = project_.is_open() ? project_.relative(m.file) : to_utf8(m.file);
    m.copy = std::make_shared<const std::string>(std::move(*bytes));
    models_.push_back(std::move(m));
    return models_.back().id;
}

std::string SceneDocument::place_as(std::string_view model_id, const std::string& name, const Transform& at) {
    const SceneModel* const m = model(model_id);
    if (!m) throw std::runtime_error("no such model");
    Instances before = instances_;
    SceneInstance i;
    i.id = new_id();
    i.name = free_name(name.empty() ? without_extension(m->source_name) : name);
    i.model = m->id;
    i.placed = transform_of(at);
    instances_.push_back(i);
    push("Place " + i.name, std::move(before));
    return i.id;
}

std::vector<std::string> SceneDocument::duplicate(const std::vector<std::string>& ids) {
    std::vector<std::string> made;
    Instances before = instances_;
    std::string label;
    for (const std::string& id : ids) {
        const SceneInstance* const of = instance(id);
        if (!of) continue;
        SceneInstance i = *of;
        i.id = new_id();
        i.name = free_name(of->name);
        i.placed.position[0] += kBeside;
        i.placed.position[2] += kBeside;
        i.locked = false;
        label = made.empty() ? "Duplicate " + of->name : "Duplicate Instances";
        made.push_back(i.id);
        instances_.push_back(std::move(i));
    }
    if (!made.empty()) push(std::move(label), std::move(before));
    return made;
}

std::vector<std::string> SceneDocument::remove(const std::vector<std::string>& ids) {
    std::vector<std::string> gone;
    Instances before = instances_;
    std::string label;
    for (const std::string& id : ids) {
        const auto it = std::ranges::find(instances_, id, &SceneInstance::id);
        if (it == instances_.end() || it->locked) continue;
        label = gone.empty() ? "Delete " + it->name : "Delete Instances";
        gone.push_back(id);
        instances_.erase(it);
    }
    if (!gone.empty()) push(std::move(label), std::move(before));
    return gone;
}

void SceneDocument::rename(std::string_view id, std::string_view name) {
    SceneInstance* const i = find(id);
    const std::string to = trimmed(name);
    if (!i || to.empty() || to == i->name) return;
    Instances before = instances_;
    i->name = to;
    push("Rename Instance", std::move(before));
}

void SceneDocument::show(std::string_view id, bool visible) {
    SceneInstance* const i = find(id);
    if (!i || i->visible == visible) return;
    Instances before = instances_;
    i->visible = visible;
    push(visible ? "Show Instance" : "Hide Instance", std::move(before));
}

void SceneDocument::lock(std::string_view id, bool locked) {
    SceneInstance* const i = find(id);
    if (!i || i->locked == locked) return;
    Instances before = instances_;
    i->locked = locked;
    push(locked ? "Lock Instance" : "Unlock Instance", std::move(before));
}

void SceneDocument::transform(std::string_view id, const Transform& to) {
    const SceneInstance* const i = instance(id);
    if (!i || i->locked) return;
    const std::string label = "Transform " + i->name;
    begin();
    move(id, to);
    end(label);
}

void SceneDocument::begin() {
    if (!before_) before_ = instances_;
}

void SceneDocument::move(std::string_view id, const Transform& to) {
    SceneInstance* const i = find(id);
    if (!i || i->locked) return;
    i->placed = transform_of(to);
    changed();
}

void SceneDocument::end(const std::string& label) {
    auto before = std::exchange(before_, std::nullopt);
    if (!before) return;
    if (std::ranges::equal(*before, instances_, [](const SceneInstance& a, const SceneInstance& b) { return a.id == b.id && alike(a.placed, b.placed); })) return;
    push(label, std::move(*before));
}

// ---- The models' files ------------------------------------------------------------------------------------------------------------------

bool SceneDocument::reload(const fs::path& omo, std::string* error) {
    const fs::path file = normalized(omo);
    const auto is_it = [&](const SceneModel& m) { return m.file == file || (!m.asset && m.stored && project_.resolve(*m.stored) == file); };
    if (std::ranges::none_of(models_, is_it)) return false;
    auto bytes = read_file(file);
    try {
        if (!bytes) throw std::runtime_error("cannot be read");
        const auto asset = shelf_->model(*bytes);
        const auto copy = std::make_shared<const std::string>(std::move(*bytes));
        for (SceneModel& m : models_) {
            if (!is_it(m)) continue;
            m.asset = asset;
            m.copy = copy;
            m.file = file;
            m.from = SceneModel::From::file;
        }
        changed();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

std::size_t SceneDocument::wanting_import() const { return static_cast<std::size_t>(std::ranges::count_if(models_, &SceneModel::wants_import)); }

int SceneDocument::import_models() {
    if (!project_.is_open()) return 0;
    int count = 0;
    for (SceneModel& m : models_) {
        if (!m.wants_import() || !m.copy || m.copy->empty()) continue;
        // A file of that name with the same content is it already; with another content it keeps its name.
        const fs::path name = from_utf8(m.source_name).filename();
        fs::path to = project_.root() / name;
        std::error_code ec;
        const auto free = [&] { return !fs::exists(to, ec) || read_file(to) == *m.copy; };
        for (int n = 1; !free() && n < 1000; ++n) to = project_.root() / from_utf8(std::format("{}_{}{}", to_utf8(name.stem()), n, to_utf8(name.extension())));
        std::string error;
        if (!free() || (!fs::exists(to, ec) && !write_file(to, *m.copy, &error))) {
            log_error("{} is not imported: {}", m.source_name, error.empty() ? "its name is taken" : error);
            continue;
        }
        m.file = normalized(to);
        m.stored = project_.relative(m.file);
        m.from = SceneModel::From::file;
        ++count;
    }
    if (count > 0) touched_ = true, changed();
    return count;
}

// ---- What is chosen ---------------------------------------------------------------------------------------------------------------------

void SceneSelection::select(std::string_view id) {
    ids_.assign(1, std::string(id));
    anchor_ = id;
}

void SceneSelection::toggle(std::string_view id) {
    if (std::erase(ids_, id) == 0) ids_.emplace_back(id);
    anchor_ = id;
}

void SceneSelection::select_to(std::string_view id, const std::vector<const SceneInstance*>& in_order) {
    const auto place = [&](std::string_view of) { return std::ranges::find(in_order, of, [](const SceneInstance* i) { return std::string_view(i->id); }); };
    auto from = place(anchor_), to = place(id);
    if (anchor_.empty() || from == in_order.end() || to == in_order.end()) return select(id);
    if (to < from) std::swap(from, to);
    ids_.clear();
    for (; from <= to; ++from) ids_.push_back((*from)->id);  // the anchor stays: the next one goes from there, too
}

void SceneSelection::remove(std::string_view id) {
    std::erase(ids_, id);
    if (anchor_ == id) anchor_ = first();
}

bool SceneSelection::has(std::string_view id) const { return std::ranges::contains(ids_, id); }

std::vector<std::string> SceneSelection::in_order(const std::vector<const SceneInstance*>& of) const {
    std::vector<std::string> out;
    for (const SceneInstance* i : of) {
        if (has(i->id)) out.push_back(i->id);
    }
    return out;
}

}  // namespace mason::editor
