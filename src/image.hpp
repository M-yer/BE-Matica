#pragma once

#include <cstdint>
#include <cstddef>
#include <span>
#include <vector>

namespace bematica {

struct Image {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;  // w * h * 4, row 0 on top
};

// PNG, JPEG or TGA to 8-bit RGBA.
bool decodeImage(std::span<const uint8_t> data, Image &out, size_t maxPixels = SIZE_MAX);

}  // namespace bematica
