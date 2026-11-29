/* The one translation unit that compiles pl_mpeg's implementation (MPEG-1 video decoder +
 * MPEG-PS demuxer). Built as its own static library (cenda_pl_mpeg) without the strict Cenda
 * warning set and with hidden visibility; only the cmv_* functions in video.cpp are exported.
 * The header uses these without including them, so they come first. */
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>

#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"
