#include "app/assistant/prose.hpp"

#include "assistant/text.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"

#ifdef MASON_EDITOR_PAINT
#include "mason/paint.h"
#endif

#include <algorithm>
#include <cmath>

namespace mason::editor {

using assistant::Block;

// The Java editor's measures.
namespace {
constexpr float kBody = 14, kParagraphGap = 5, kHeadingGap = 9, kBulletGap = 2, kEdge = 2, kBullet = 10, kDeeper = 14;
}

struct ChatProse::Line {
    std::unique_ptr<uidoc::PaintObject> text;
    float indent = 0, gap = 0, height = 0;
};
struct ChatProse::Piece {
    std::vector<Line> lines;
    float height = 0;
    std::optional<Block> code;
    std::unique_ptr<UiSurface> picture;  // while it is on screen
    float scale = 0;                     // it was painted at
    bool seen = false;
};
struct ChatProse::Layout {
    float width = 0;
    std::size_t length = 0;
    Look look;
    std::vector<Piece> pieces;
    bool seen = false;
};

#ifdef MASON_EDITOR_PAINT

namespace {
std::uint32_t argb(ImU32 c) { return (c & 0xff00ff00u) | (c & 0xffu) << 16 | (c >> 16 & 0xffu); }
}  // namespace

ChatProse::Look ChatProse::look() {
    const auto of = [](ImGuiCol c) { return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(c)); };
    return {of(ImGuiCol_Text), of(ImGuiCol_HeaderActive), of(ImGuiCol_FrameBg)};
}

bool ChatProse::works() {
    if (broken_ || fonts_) return !broken_;
    broken_ = !uidoc::paint_problem().empty();
    if (broken_) return false;
    std::vector<uidoc::Typeface> faces;
    std::vector<const mp_object*> all;
    for (const char* const name : {"Regular", "Bold", "Medium"}) {
        const auto font = embedded_file(std::string("/fonts/JetBrainsMono-") + name + ".ttf");
        if (auto face = font ? uidoc::typeface_from(*font) : nullptr) all.push_back(faces.emplace_back(std::move(face))->get());
    }
    mp_object* const made = mp_fonts_create(all.data(), static_cast<std::int32_t>(all.size()));
    broken_ = made == nullptr;
    if (broken_) log_error("Chats are written without Skia: {}", mp_last_error());
    else fonts_ = std::make_shared<const uidoc::PaintObject>(made);
    return !broken_;
}

ChatProse::Line ChatProse::paragraph(const std::vector<assistant::Span>& spans, float size, bool bold, float indent, float gap, float width, const Look& look) {
    // The accent on its way to the colour of text: tinted, not neon.
    const auto tint = [&](int shift) { return ((look.accent >> shift & 0xffu) * 2 + (look.text >> shift & 0xffu)) / 3 << shift; };
    const ImU32 code = 0xff000000u | tint(0) | tint(8) | tint(16);
    std::vector<mp_text_span> out;
    for (const assistant::Span& s : spans) {
        out.push_back({s.text.data(), static_cast<std::int32_t>(s.text.size()), size, argb(s.code ? code : look.text), s.code ? argb(look.surface) : 0, bold || s.bold});
    }
    if (out.empty()) out.push_back({"", 0, size, argb(look.text), 0, bold});
    Line line{std::make_unique<uidoc::PaintObject>(mp_paragraph_create(fonts_->get(), out.data(), static_cast<std::int32_t>(out.size()), std::max(40.f, width - indent - 4))), indent, gap, 0};
    line.height = mp_paragraph_height(line.text->get());
    return line;
}

ChatProse::Layout& ChatProse::layout(const assistant::Message& m, float width) {
    std::shared_ptr<Layout>& l = layouts_[m.id];
    if (l && l->length == m.text.size() && std::abs(l->width - width) < 1 && l->look == look()) return *l;
    auto made = std::make_shared<Layout>(Layout{.width = width, .length = m.text.size(), .look = look(), .pieces = {}});
    const auto prose = [&]() -> Piece& {
        if (made->pieces.empty() || made->pieces.back().code) made->pieces.emplace_back().height = kEdge * 2;
        return made->pieces.back();
    };
    for (Block& b : assistant::parse_markdown(m.text)) {
        if (b.kind == Block::Kind::code) {
            made->pieces.emplace_back().code = std::move(b);
            continue;
        }
        Piece& p = prose();
        const auto gap = [&](float g) { return p.lines.empty() ? 0 : g; };
        if (b.kind == Block::Kind::heading) {
            p.lines.push_back(paragraph(b.spans, kBody + static_cast<float>(4 - b.level), true, 0, gap(kHeadingGap), width, made->look));
        } else if (b.kind == Block::Kind::bullet) {
            b.spans.insert(b.spans.begin(), assistant::Span{b.marker + " "});
            p.lines.push_back(paragraph(b.spans, kBody, false, kBullet + static_cast<float>(b.level) * kDeeper, gap(kBulletGap), width, made->look));
        } else {
            p.lines.push_back(paragraph(b.spans, kBody, false, 0, gap(kParagraphGap), width, made->look));
        }
        p.height += p.lines.back().gap + p.lines.back().height;
    }
    if (l) {  // the textures go on
        for (std::size_t i = 0; i < std::min(l->pieces.size(), made->pieces.size()); ++i) made->pieces[i].picture = std::move(l->pieces[i].picture);
    }
    l = std::move(made);
    return *l;
}

void ChatProse::draw_piece(Piece& p, const assistant::Message& m, float width, const std::string& id) {
    const float scale = ChatProse::scale();
    const ImVec2 size{width * scale, p.height * scale};
    if (!ImGui::IsRectVisible({1, size.y})) {
        ImGui::Dummy(size);
        return;
    }
    p.seen = true;
    if (!p.picture) p.picture = std::make_unique<UiSurface>(UiSurface::Path::raster), p.scale = 0;  // the CPU paints, as in the Java editor
    if (p.scale != scale) {
        try {
            p.picture->paint(std::max(1, static_cast<int>(std::floor(size.x + 0.5f))), std::max(1, static_cast<int>(std::floor(size.y + 0.5f))), [&](mp_surface& s) {
                mp_surface_clear(&s, 0);
                const std::int32_t before = mp_save(&s);
                mp_scale(&s, scale, scale);
                float y = kEdge;
                for (const Line& l : p.lines) {
                    y += l.gap;
                    mp_draw_paragraph(&s, l.text->get(), l.indent, y);
                    y += l.height;
                }
                mp_restore_to(&s, before);
            });
            p.scale = scale;
        } catch (const std::exception& e) {
            log_error("Chats are written without Skia: {}", e.what());
            broken_ = true;
            return;
        }
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Image(static_cast<ImTextureID>(p.picture->texture()), size, {0, 0}, {p.picture->u1(), p.picture->v1()});
    ImGui::SetCursorScreenPos(at);
    ImGui::InvisibleButton(id.c_str(), size);
    const std::string menu = id + "menu";
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup(menu.c_str());
    if (ImGui::BeginPopup(menu.c_str())) {
        if (ImGui::MenuItem("Copy message")) ImGui::SetClipboardText(m.text.c_str());
        ImGui::EndPopup();
    }
}

#else

ChatProse::Look ChatProse::look() { return {}; }
bool ChatProse::works() { return false; }
ChatProse::Line ChatProse::paragraph(const std::vector<assistant::Span>&, float, bool, float, float, float, const Look&) { return {}; }
ChatProse::Layout& ChatProse::layout(const assistant::Message& m, float) { return *(layouts_[m.id] = std::make_shared<Layout>()); }
void ChatProse::draw_piece(Piece&, const assistant::Message&, float, const std::string&) {}

#endif

float ChatProse::scale() {
    const ImGuiStyle& s = ImGui::GetStyle();
    return std::clamp(s.FontScaleMain * s.FontScaleDpi, 0.5f, 4.f);
}

void ChatProse::begin_frame() {
    for (auto& [id, l] : layouts_) {
        l->seen = false;
        for (Piece& p : l->pieces) p.seen = false;
    }
}

void ChatProse::draw(const assistant::Message& m, float width, const std::function<void(const Block&, int)>& code) {
    Layout& l = layout(m, width);
    l.seen = true;
    int prose = 0, codes = 0;
    for (Piece& p : l.pieces) {
        if (p.code) code(*p.code, codes++);
        else draw_piece(p, m, width, "##prose" + std::to_string(m.id) + "_" + std::to_string(prose++));
    }
}

void ChatProse::end_frame() {
    std::erase_if(layouts_, [](const auto& l) { return !l.second->seen; });
    for (auto& [id, l] : layouts_) {
        for (Piece& p : l->pieces) {
            if (!p.seen) p.picture.reset();
        }
    }
}

}  // namespace mason::editor
