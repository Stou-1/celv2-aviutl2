#pragma once
// AviUtl2 frames (PA64) to the y4m that celv2enc reads (C420p10).
#include <cstddef>
#include <cstdint>
#include <string>

namespace celv2 {

// PA64 rows come top row first: x264guiEx 4.00 (AviUtl2 support) reads row y at frame + y * width * 4
// (github.com/rigaya/x264guiEx, x264guiEx/encode/convert_avx2.cpp, convert_pa64_to_yuv444_avx2).
constexpr bool kPa64TopDown = true;

std::string Y4mHeader(int w, int h, int rate, int scale);

// 10-bit 4:2:0 planes (Y, then U and V at w/2 x h/2), one little-endian 16-bit word per sample.
constexpr size_t I010FrameBytes(int w, int h) { return size_t(w) * h * 3; }

// pa64: w*h RGBA pixels, 16 bits each, premultiplied alpha (used as is: transparency shows as black).
// BT.709, limited range. Chroma is converted from the mean RGB of each 2x2 block (centred siting).
// w and h must be even. out holds I010FrameBytes(w, h) / 2 words.
void Pa64ToI010(const uint16_t* pa64, int w, int h, uint16_t* out);

}  // namespace celv2
