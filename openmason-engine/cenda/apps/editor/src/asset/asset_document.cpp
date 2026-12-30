#include "asset/asset_document.hpp"

#include "asset/container.hpp"
#include "asset/fx_checks.hpp"
#include "asset/numbers.hpp"
#include "asset/sprite_meshes.hpp"

#include <limits>
#include <stdexcept>
#include <tuple>

namespace mason::editor::asset {

AssetDocument::AssetDocument(const AssetContainer& c, const fs::path& file, Forms& forms, ObjectIndex& objects)
    : Document(to_utf8(file.stem())), container_(c), forms_(forms), objects_(objects), read_(read(file)) {
    AssetState s = read_container(container_, std::as_bytes(std::span(read_)), to_utf8(file));
    ++forms_.opened;
    forms_.load(container_, s);
    original_ = state_ = std::make_shared<const AssetState>(std::move(s));
}

namespace {

// Entries nobody knows are never edited.
bool same(const AssetState& a, const AssetState& b) {
    const auto texts = [](const AssetState& s) { return std::tie(s.id, s.name, s.type, s.pack, s.author, s.description, s.created); };
    const auto parts = [](const AssetState& s) { return std::tie(s.model, s.content, s.mesh, s.states, s.default_state, s.variants, s.sounds, s.fx, s.character); };
    return texts(a) == texts(b) && parts(a) == parts(b) && a.forms == b.forms && a.manifest == b.manifest;
}

}  // namespace

void AssetDocument::edit(const std::string& label, const std::string& merge_key, const std::function<void(AssetState&)>& change) {
    auto changed = std::make_shared<AssetState>(*state_);
    change(*changed);
    if (same(*changed, *state_)) return;
    const auto to = [this](std::shared_ptr<const AssetState> s) {
        return [this, s = std::move(s)] {
            state_ = s;
            ++revision_;
        };
    };
    StepHistory::Step step{label, to(state_), to(changed), merge_key};
    step.redo();
    static_cast<StepHistory&>(history()).push(std::move(step));
}

void AssetDocument::seal() { static_cast<StepHistory&>(history()).seal(); }

std::optional<Problem> AssetDocument::problem() const {
    const AssetState& s = *state_;
    const auto first = [](const char* tab, std::size_t rows, const auto& check) -> std::optional<Problem> {
        for (std::size_t i = 0; i < rows; ++i) {
            if (std::string why = check(i); !why.empty()) return Problem{tab, std::move(why)};
        }
        return std::nullopt;
    };
    if (auto p = first(Problem::kStates, s.states.size(), [&](std::size_t i) { return state_problem(container_, s, i); })) return p;
    if (auto p = first(Problem::kVariants, s.variants.size(), [&](std::size_t i) { return variant_problem(s, i); })) return p;
    if (auto p = first(Problem::kSounds, s.sounds.size(), [&](std::size_t i) { return sound_problem(s, i); })) return p;
    if (auto p = first(Problem::kFx, s.fx.size(), [&](std::size_t i) { return fx_problem(s, i, catalog_.get()); })) return p;
    for (const AssetSection* section : forms_.sections(container_.id, false)) {
        if (std::string why = forms_.check(container_, *section, s); !why.empty()) return Problem{section->metadata ? Problem::kMetadata : section->id, std::move(why)};
    }
    return std::nullopt;  // a character that does not fit is shown on its tab and does not hold a save back, as in Java's window
}

AssetState AssetDocument::written(bool strict) const {
    AssetState out = *state_;
    for (const AssetSection* const failed : forms_.write(container_, out)) {
        // What somebody changed there would be lost without a word.
        const auto now = state_->forms.find(failed->id), before = original_->forms.find(failed->id);
        const bool edited = now != state_->forms.end() && (before == original_->forms.end() || now->second != before->second);
        if (strict && edited) throw std::runtime_error("section '" + failed->title + "' could not be written (see the log)");
    }
    return out;
}

std::optional<ObjectIndex::Taken> AssetDocument::conflict() const { return holder_of_number(container_, written(), objects_); }

std::string AssetDocument::bytes() const {
    if (state_ == original_ || same(*state_, *original_)) return read_;
    if (const auto p = problem()) throw std::runtime_error(p->text);
    AssetState out = written(true);
    note_.clear();
    make_meshes(container_, out, false, &note_);
    return write_container(container_, out);
}

Value AssetDocument::manifest() const {
    AssetState out = written();
    make_meshes(container_, out, false);
    return parse_json(write_manifest(container_, out)).value_or(Value());
}

std::optional<ObjectIndex::Taken> holder_of_number(const AssetContainer& c, const AssetState& written, ObjectIndex& objects) {
    const NumericIds* numbers = objects.numbers_of(c.id, written.type);
    if (numbers == nullptr) return std::nullopt;
    for (const std::string& pointer : numbers->number) {
        const Value& number = written.manifest.at_pointer(pointer);
        if (!number.is_number()) continue;
        const std::int64_t n = number.as_integer(-1);
        return n < 0 || n > std::numeric_limits<int>::max() ? std::nullopt : objects.holder(*numbers, static_cast<int>(n), trimmed(written.id));
    }
    return std::nullopt;
}

}  // namespace mason::editor::asset
