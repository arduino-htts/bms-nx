// Declarations for the vendored stb_vorbis decoder.
//
// vendor/stb_vorbis.c is compiled as C (see CMakeLists.txt); this header pulls
// in only its declarations so C++ callers stay clean.
#pragma once

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
