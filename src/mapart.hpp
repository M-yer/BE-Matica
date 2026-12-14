#pragma once

#include "image.hpp"
#include "library.hpp"
#include "mapart_palette.hpp"

namespace bematica::mapart {

enum class Dither { None, FloydSteinberg, Atkinson, Stucki };
struct Options {
  int mapsX = 1, mapsZ = 1;
  bool staircase = false, nearest = false;
  Dither dither = Dither::Stucki;
  // -1 disables this color, 0 uses its default block, 1 uses its alternative.
  std::array<int, std::size(colors)> choices{};
  // Max .mcstructure size in bytes for staircase height budgeting (0 = auto from availableMemory(), capped at 128 MiB).
  size_t maxFileBytes = 0;
};
struct Result {
  Structure structure;
  Image preview;
  std::vector<Material> materials;
};

bool generate(const Image &source, const Options &options, Result &result, std::string &error);
bool readPicture(const std::filesystem::path &path, Image &image, std::string &error);

} // namespace bematica::mapart
