#include "fallback_fonts.hpp"

#if defined(_WIN32)
#  include "include/ports/SkTypeface_win.h"
#elif defined(__APPLE__)
#  include "include/ports/SkFontMgr_mac_ct.h"
#else
#  include "include/core/SkData.h"
#  include "include/core/SkFontStyle.h"
#  include "include/core/SkStream.h"
#  include "include/core/SkTypeface.h"
#  include "include/ports/SkFontMgr_empty.h"

#  include <dlfcn.h>

#  include <map>
#  include <mutex>
#  include <string>
#  include <utility>
#endif

namespace mason::paint {

#if defined(_WIN32)

sk_sp<SkFontMgr> fallback_fonts() { return SkFontMgr_New_DirectWrite(); }

#elif defined(__APPLE__)

sk_sp<SkFontMgr> fallback_fonts() { return SkFontMgr_New_CoreText(nullptr); }

#else

namespace {

// Fontconfig's own names and numbers; its ABI has not changed since 2.0.
class Fontconfig {
    bool missing = false;  // a function; before all of them

public:
    void* library = dlopen("libfontconfig.so.1", RTLD_LAZY | RTLD_LOCAL);
    void* (*load)() = get<void* (*)()>("FcInitLoadConfigAndFonts");
    void (*free_config)(void*) = get<void (*)(void*)>("FcConfigDestroy");
    void* (*new_pattern)() = get<void* (*)()>("FcPatternCreate");
    void (*free_pattern)(void*) = get<void (*)(void*)>("FcPatternDestroy");
    int (*add_int)(void*, const char*, int) = get<int (*)(void*, const char*, int)>("FcPatternAddInteger");
    int (*add_bool)(void*, const char*, int) = get<int (*)(void*, const char*, int)>("FcPatternAddBool");
    int (*add_set)(void*, const char*, const void*) = get<int (*)(void*, const char*, const void*)>("FcPatternAddCharSet");
    int (*add_languages)(void*, const char*, const void*) = get<int (*)(void*, const char*, const void*)>("FcPatternAddLangSet");
    void* (*new_set)() = get<void* (*)()>("FcCharSetCreate");
    int (*add_character)(void*, std::uint32_t) = get<int (*)(void*, std::uint32_t)>("FcCharSetAddChar");
    int (*has_character)(const void*, std::uint32_t) = get<int (*)(const void*, std::uint32_t)>("FcCharSetHasChar");
    void (*free_set)(void*) = get<void (*)(void*)>("FcCharSetDestroy");
    void* (*new_languages)() = get<void* (*)()>("FcLangSetCreate");
    int (*add_language)(void*, const unsigned char*) = get<int (*)(void*, const unsigned char*)>("FcLangSetAdd");
    void (*free_languages)(void*) = get<void (*)(void*)>("FcLangSetDestroy");
    int (*substitute)(void*, void*, int) = get<int (*)(void*, void*, int)>("FcConfigSubstitute");
    void (*defaults)(void*) = get<void (*)(void*)>("FcDefaultSubstitute");
    void* (*match)(void*, void*, int*) = get<void* (*)(void*, void*, int*)>("FcFontMatch");
    int (*get_string)(const void*, const char*, int, unsigned char**) = get<int (*)(const void*, const char*, int, unsigned char**)>("FcPatternGetString");
    int (*get_int)(const void*, const char*, int, int*) = get<int (*)(const void*, const char*, int, int*)>("FcPatternGetInteger");
    int (*get_set)(const void*, const char*, int, void**) = get<int (*)(const void*, const char*, int, void**)>("FcPatternGetCharSet");
    bool whole = library != nullptr && !missing;

private:
    template <typename F>
    F get(const char* name) {
        void* const at = library == nullptr ? nullptr : dlsym(library, name);
        if (at == nullptr) missing = true;
        return reinterpret_cast<F>(at);
    }
};

constexpr int kFound = 0;       // FcResultMatch
constexpr int kForPattern = 0;  // FcMatchPattern

int weight_of(int css) { return css >= 700 ? 200 : css >= 600 ? 180 : css >= 500 ? 100 : 80; }  // FC_WEIGHT_*

class SystemFonts final : public SkFontMgr {
public:
    explicit SystemFonts(const Fontconfig& fc) : fc_(fc), config_(fc.load()) {}
    ~SystemFonts() override {
        if (config_ != nullptr) fc_.free_config(config_);
    }

private:
    int onCountFamilies() const override { return 0; }
    void onGetFamilyName(int, SkString* name) const override { name->reset(); }
    sk_sp<SkFontStyleSet> onCreateStyleSet(int) const override { return SkFontStyleSet::CreateEmpty(); }
    sk_sp<SkFontStyleSet> onMatchFamily(const char*) const override { return SkFontStyleSet::CreateEmpty(); }
    sk_sp<SkTypeface> onMatchFamilyStyle(const char*, const SkFontStyle&) const override { return nullptr; }

    sk_sp<SkTypeface> onMatchFamilyStyleCharacter(const char*, const SkFontStyle& style, const char* languages[], int count, SkUnichar character) const override {
        if (config_ == nullptr) return nullptr;
        const std::lock_guard lock(mutex_);
        const auto code = static_cast<std::uint32_t>(character);
        void* const pattern = fc_.new_pattern();
        fc_.add_int(pattern, "weight", weight_of(style.weight()));
        fc_.add_int(pattern, "slant", style.slant() == SkFontStyle::kUpright_Slant ? 0 : 100);
        fc_.add_bool(pattern, "scalable", 1);
        void* const wanted = fc_.new_set();
        fc_.add_character(wanted, code);
        fc_.add_set(pattern, "charset", wanted);
        fc_.free_set(wanted);
        if (count > 0) {
            void* const all = fc_.new_languages();
            for (int i = count; i-- > 0;) fc_.add_language(all, reinterpret_cast<const unsigned char*>(languages[i]));
            fc_.add_languages(pattern, "lang", all);
            fc_.free_languages(all);
        }
        fc_.substitute(config_, pattern, kForPattern);
        fc_.defaults(pattern);
        int result = 0, index = 0;
        void* const font = fc_.match(config_, pattern, &result);
        fc_.free_pattern(pattern);
        if (font == nullptr) return nullptr;
        unsigned char* file = nullptr;
        void* has = nullptr;
        sk_sp<SkTypeface> out;
        if (fc_.get_string(font, "file", 0, &file) == kFound && fc_.get_set(font, "charset", 0, &has) == kFound && fc_.has_character(has, code) != 0) {
            fc_.get_int(font, "index", 0, &index);
            sk_sp<SkTypeface>& kept = faces_[{reinterpret_cast<const char*>(file), index}];
            if (!kept) kept = files_->makeFromFile(reinterpret_cast<const char*>(file), index);
            out = kept;
        }
        fc_.free_pattern(font);
        return out;
    }

    sk_sp<SkTypeface> onMakeFromData(sk_sp<SkData> data, int index) const override { return files_->makeFromData(std::move(data), index); }
    sk_sp<SkTypeface> onMakeFromStreamIndex(std::unique_ptr<SkStreamAsset> stream, int index) const override { return files_->makeFromStream(std::move(stream), index); }
    sk_sp<SkTypeface> onMakeFromStreamArgs(std::unique_ptr<SkStreamAsset> stream, const SkFontArguments& args) const override {
        return files_->makeFromStream(std::move(stream), args);
    }
    sk_sp<SkTypeface> onMakeFromFile(const char* path, int index) const override { return files_->makeFromFile(path, index); }
    sk_sp<SkTypeface> onLegacyMakeTypeface(const char*, SkFontStyle) const override { return nullptr; }

    const Fontconfig& fc_;
    void* const config_;
    const sk_sp<SkFontMgr> files_ = SkFontMgr_New_Custom_Empty();
    mutable std::mutex mutex_;
    mutable std::map<std::pair<std::string, int>, sk_sp<SkTypeface>> faces_;
};

}  // namespace

sk_sp<SkFontMgr> fallback_fonts() {
    static const Fontconfig fontconfig;
    return fontconfig.whole ? sk_make_sp<SystemFonts>(fontconfig) : nullptr;
}

#endif

}  // namespace mason::paint
