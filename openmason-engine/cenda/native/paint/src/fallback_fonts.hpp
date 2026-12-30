// The system's fonts, only to find one that has a character the given fonts lack (an emoji, a Chinese one).
#pragma once

#include "include/core/SkFontMgr.h"

namespace mason::paint {

// Null where the system offers none. On Linux that asks Fontconfig, taken along only when it is there: this library does not need it.
sk_sp<SkFontMgr> fallback_fonts();

}  // namespace mason::paint
