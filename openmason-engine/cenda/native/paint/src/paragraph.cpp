// Paragraphs of mason/paint.h: Skia's own text layout (skparagraph), with this library's line breaks instead of ICU's.
#include "fallback_fonts.hpp"
#include "paint_internal.hpp"
#include "text_breaks.hpp"
#include "text_edit.hpp"

#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TypefaceFontProvider.h"
#include "modules/skunicode/src/SkUnicode_hardcoded.h"

#include <algorithm>
#include <string>
#include <vector>

using mason::paint::fail_null;
using mason::paint::get;
using mason::paint::guarded;
namespace text = skia::textlayout;

namespace {

constexpr const char* kFamily = "mason";

// What skparagraph asks of a text. Everything reads from left to right.
class Unicode final : public SkUnicodeHardCodedCharProperties {
public:
    SkString toUpper(const SkString& s) override { return s; }
    SkString toUpper(const SkString& s, const char*) override { return s; }
    std::unique_ptr<SkBidiIterator> makeBidiIterator(const uint16_t[], int, SkBidiIterator::Direction) override { return nullptr; }
    std::unique_ptr<SkBidiIterator> makeBidiIterator(const char[], int, SkBidiIterator::Direction) override { return nullptr; }
    std::unique_ptr<SkBreakIterator> makeBreakIterator(const char[], BreakType) override { return nullptr; }
    std::unique_ptr<SkBreakIterator> makeBreakIterator(BreakType) override { return nullptr; }
    bool getBidiRegions(const char[], int units, TextDirection, std::vector<BidiRegion>* out) override {
        out->emplace_back(0, static_cast<Position>(units), BidiLevel{0});
        return true;
    }
    bool getWords(const char[], int, const char*, std::vector<Position>*) override { return false; }
    bool getUtf8Words(const char[], int, const char*, std::vector<Position>*) override { return false; }
    bool getSentences(const char[], int, const char*, std::vector<Position>*) override { return false; }
    void reorderVisual(const BidiLevel[], int count, int32_t order[]) override {
        for (int i = 0; i < count; ++i) order[i] = i;
    }
    bool computeCodeUnitFlags(char16_t[], int, bool, skia_private::TArray<CodeUnitFlags, true>*) override { return false; }

    bool computeCodeUnitFlags(char utf8[], int units, bool tabs, skia_private::TArray<CodeUnitFlags, true>* flags) override {
        flags->clear();
        flags->push_back_n(units + 1, kNoCodeUnitFlag);
        const auto add = [&](std::size_t at, int flag) { (*flags)[static_cast<int>(at)] = static_cast<CodeUnitFlags>((*flags)[static_cast<int>(at)] | flag); };
        std::u32string characters;
        std::u16string utf16;
        std::vector<std::size_t> starts, starts16;  // of every character
        const char* const end = utf8 + units;
        for (const char* p = utf8; p < end;) {
            const auto from = static_cast<std::size_t>(p - utf8);
            SkUnichar c = SkUTF::NextUTF8(&p, end);
            if (c < 0) c = 0xFFFD;
            if (p <= utf8 + from) p = end;
            starts.push_back(from);
            starts16.push_back(utf16.size());
            characters += static_cast<char32_t>(c);
            uint16_t two[2];
            const std::size_t n = SkUTF::ToUTF16(c, two);
            for (std::size_t i = 0; i < n; ++i) utf16 += static_cast<char16_t>(two[i]);
            if (tabs && isTabulation(c)) {
                add(from, kTabulation);
                c = ' ';
                utf8[from] = ' ';
            }
            for (std::size_t i = from; i < static_cast<std::size_t>(p - utf8); ++i) {
                if (isSpace(c)) add(i, kPartOfIntraWordBreak);
                if (isWhitespace(c)) add(i, kPartOfWhiteSpaceBreak);
                if (isControl(c)) add(i, kControl);
                if (isIdeographic(c)) add(i, kIdeographic);
            }
        }
        starts.push_back(static_cast<std::size_t>(units));
        starts16.push_back(utf16.size());
        const auto breaks = mason::paint::line_breaks(characters);
        for (std::size_t i = 0; i < breaks.size(); ++i) {
            if (breaks[i] != mason::paint::LineBreak::none) add(starts[i], breaks[i] == mason::paint::LineBreak::must ? kHardLineBreakBefore : kSoftLineBreakBefore);
        }
        for (std::size_t at = 0;;) {
            const auto i = std::ranges::lower_bound(starts16, at) - starts16.begin();
            add(starts[static_cast<std::size_t>(i)], kGraphemeStart);
            if (at >= utf16.size()) break;
            at = std::max(at + 1, mason::ui::next_cluster(utf16, at));
        }
        return true;
    }
};

const sk_sp<SkUnicode>& unicode() {
    static const sk_sp<SkUnicode> u = sk_make_sp<Unicode>();
    return u;
}

text::TextStyle style_of(const mp_text_span& s) {
    text::TextStyle out;
    out.setFontFamilies({SkString(kFamily)});
    out.setFontSize(s.size);
    out.setColor(s.argb);
    out.setFontStyle(s.bold != 0 ? SkFontStyle::Bold() : SkFontStyle::Normal());
    if (s.background >> 24 != 0) {
        SkPaint back;
        back.setColor(s.background);
        back.setAntiAlias(true);
        out.setBackgroundPaint(back);
    }
    return out;
}

}  // namespace

mp_object* mp_fonts_create(const mp_object* const* typefaces, int32_t count) {
    if (typefaces == nullptr || count <= 0) return fail_null<mp_object>("mp_fonts_create: no typefaces");
    return guarded([&]() -> mp_object* {
        auto given = sk_make_sp<text::TypefaceFontProvider>();
        for (int32_t i = 0; i < count; ++i) {
            const auto* face = get<sk_sp<SkTypeface>>(typefaces[i]);
            if (face == nullptr || *face == nullptr) return fail_null<mp_object>("mp_fonts_create: not a typeface");
            given->registerTypeface(*face, SkString(kFamily));
        }
        auto fonts = sk_make_sp<text::FontCollection>();
        fonts->setAssetFontManager(std::move(given));
        fonts->setDefaultFontManager(mason::paint::fallback_fonts());
        fonts->enableFontFallback();
        return new mp_object{std::move(fonts)};
    }, nullptr);
}

mp_object* mp_paragraph_create(const mp_object* fonts, const mp_text_span* spans, int32_t count, float width) {
    const auto* collection = get<sk_sp<text::FontCollection>>(fonts);
    if (collection == nullptr || spans == nullptr || count <= 0) return fail_null<mp_object>("mp_paragraph_create: bad arguments");
    return guarded([&]() -> mp_object* {
        text::ParagraphStyle style;
        style.setTextStyle(style_of(spans[0]));
        const auto builder = text::ParagraphBuilder::make(style, *collection, unicode());
        for (int32_t i = 0; i < count; ++i) {
            if (spans[i].utf8 == nullptr || spans[i].length <= 0) continue;
            builder->pushStyle(style_of(spans[i]));
            builder->addText(spans[i].utf8, static_cast<size_t>(spans[i].length));
            builder->pop();
        }
        std::shared_ptr<text::Paragraph> out = builder->Build();
        out->layout(width);
        return new mp_object{std::move(out)};
    }, nullptr);
}

float mp_paragraph_height(const mp_object* paragraph) {
    const auto* p = get<std::shared_ptr<text::Paragraph>>(paragraph);
    return p == nullptr ? 0 : (*p)->getHeight();
}

void mp_draw_paragraph(mp_surface* s, const mp_object* paragraph, float x, float y) {
    if (const auto* p = get<std::shared_ptr<text::Paragraph>>(paragraph)) (*p)->paint(s->canvas(), x, y);
}
