// mp_image_from_omt: a texture file as the picture documents show, too (native/ui_host).
#include "paint_internal.hpp"

#include "ui_host/paint_objects.hpp"

mp_object* mp_image_from_omt(const uint8_t* data, int64_t size) {
    if (data == nullptr || size <= 0) return mason::paint::fail_null<mp_object>("mp_image_from_omt: no bytes");
    return mason::paint::guarded([&]() -> mp_object* {
        const auto texture = mason::ui::host::texture_from(mason::ui::author::Bytes(std::string(reinterpret_cast<const char*>(data), static_cast<std::size_t>(size))));
        return texture == nullptr ? mason::paint::fail_null<mp_object>("mp_image_from_omt: not a texture file") : new mp_object{texture->image.get()->value};
    }, nullptr);
}
