#include "mapart.hpp"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <iostream>

using namespace bematica;
using namespace bematica::mapart;
namespace {
Image image(int w, int h, int gray) {
  Image im{w, h, std::vector<uint8_t>(w * h * 4, 255)};
  for (size_t i = 0; i < im.rgba.size(); i += 4)
    std::fill_n(&im.rgba[i], 3, gray);
  return im;
}
size_t colorIndex(std::string_view name) {
  for (size_t i = 0; i < std::size(colors); ++i)
    if (name == colors[i].block) return i;
  std::abort();
}
Result run(const Image &im, const Options &o) {
  std::string error;
  Result r;
  if (!generate(im, o, r, error)) {
    std::cerr << error << '\n';
    std::abort();
  }
  return r;
}
void solidAndCrop() {
  auto im = image(256, 128, 10);
  for (int y = 0; y < 128; ++y)
    for (int x = 64; x < 192; ++x)
      std::fill_n(&im.rgba[(y * im.w + x) * 4], 3, 220);
  Options o;
  for (bool nearest : {false, true}) {
    o.nearest = nearest;
    auto r = run(im, o);
    assert((r.structure.size == std::array<int, 3>{128, 1, 128}));
    assert(r.materials.size() == 1 && r.materials[0].name == "white_wool" && r.materials[0].count == 128 * 128);
    assert(r.preview.rgba == image(128, 128, 220).rgba);
  }
  o.choices[colorIndex("white_wool")] = 1;
  assert(run(im, o).materials.front().name == "white_concrete");
  for (size_t i = 0; i < std::size(colors); ++i)
    o.choices[i] = colors[i].alternative ? 1 : 0;
  assert(!run(im, o).materials.empty());
  o.choices.fill(-1);
  Result r;
  std::string error;
  assert(!generate(im, o, r, error));
  o.mapsX = 0;
  assert(!generate(im, o, r, error));
}

// Measure error after averaging each small patch in linear light, the perceived tone at a
// distance. Per-pixel nearest-color error is necessarily minimized by turning dithering off.
double light(uint8_t c) {
  double v = c / 255.;
  return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
}
double toneError(const Image &a, const Image &b) {
  double total = 0;
  for (int z = 0; z < a.h; z += 8)
    for (int x = 0; x < a.w; x += 8) {
      double sum = 0;
      for (int j = 0; j < 8; ++j)
        for (int i = 0; i < 8; ++i) {
          int pos = ((z + j) * a.w + x + i) * 4;
          sum += light(a.rgba[pos]) - light(b.rgba[pos]);
        }
      total += std::abs(sum);
    }
  return total / (a.w * a.h);
}
void gradient() {
  Options o;
  o.choices.fill(-1);
  o.choices[colorIndex("white_wool")] = o.choices[colorIndex("black_concrete")] = 0;
  auto im = image(128, 128, 0);
  for (int j = 0; j < 128; ++j)
    for (int x = 0; x < 128; ++x)
      std::fill_n(&im.rgba[(j * 128 + x) * 4], 3, 60 + x);
  o.dither = Dither::None;
  double baseline = toneError(im, run(im, o).preview);
  for (auto d : {Dither::FloydSteinberg, Dither::Atkinson, Dither::Stucki}) {
    o.dither = d;
    auto r = run(im, o);
    assert(r.materials.size() == 2 && toneError(im, r.preview) < baseline);
  }
  // Equal areas of black and white downsample to linear 0.5 (sRGB 188).
  auto stripes = image(256, 256, 0);
  for (int p = 1; p < 256 * 256; p += 2)
    std::fill_n(&stripes.rgba[4 * p], 3, 255);
  Options area;
  area.dither = Dither::None;
  assert(run(stripes, area).preview.rgba == run(image(128, 128, 188), area).preview.rgba);
}
void staircase() {
  auto im = image(128, 256, 255);
  for (int p = 128 * 128; p < 128 * 256; ++p)
    std::fill_n(&im.rgba[p * 4], 3, 180);
  Options o;
  o.mapsZ = 2;
  o.staircase = true;
  o.choices.fill(-1);
  o.choices[colorIndex("white_wool")] = 0;
  auto r = run(im, o);
  auto &s = r.structure;
  assert(s.size[0] == 128 && s.size[2] == 257 && s.size[1] <= 64);
  assert(r.materials.front().count == 128 * 257);
  bool seen[3]{};
  for (int x = 0; x < 128; ++x) {
    int last = -1;
    for (int z = 0; z < 257; ++z) {
      int y = 0;
      while (y < s.size[1] && s.layers[0][s.index(x, y, z)] < 0)
        ++y;
      assert(y < s.size[1]);
      if (z) {
        int delta = y - last;
        assert(std::abs(delta) <= 1);
        seen[delta + 1] = true;
        assert(r.preview.rgba[4 * ((z - 1) * 128 + x)] == (delta < 0 ? 180 : delta > 0 ? 255 : 220));
      }
      last = y;
    }
  }
  assert(seen[0] && seen[1] && seen[2]);
  Structure loaded;
  std::string err;
  assert(loadMcstructure(saveMcstructure(s), loaded, err));
  assert(loaded.size == s.size && loaded.layers[0] == s.layers[0] && loaded.layers[1] == s.layers[1]);
}
} // namespace
int main() {
  solidAndCrop();
  gradient();
  staircase();
  // The largest staircase must stay within the memory-aware budget and reload cleanly.
  Options big;
  big.mapsX = big.mapsZ = 4;
  big.staircase = true;
  auto largest = run(image(1, 1, 255), big);
  auto bytes = saveMcstructure(largest.structure);
  assert(bytes.size() <= (128u << 20));
  assert(largest.structure.size[0] == 512 && largest.structure.size[2] == 513);
  {
    Structure reloaded;
    std::string err;
    assert(loadMcstructure(bytes, reloaded, err));
    assert(reloaded.size == largest.structure.size);
  }
  // Low-RAM budget caps staircase height and never collapses to 0 levels.
  big.maxFileBytes = 16u << 20;
  auto capped = run(image(1, 1, 255), big);
  assert(saveMcstructure(capped.structure).size() <= (16u << 20));
  assert(capped.structure.size[1] >= 1 && capped.structure.size[1] <= 8);
  big.maxFileBytes = 1024;
  auto tiny = run(image(1, 1, 255), big);
  assert(tiny.structure.size[1] == 1);
  Options o;
  o.mapsX = o.mapsZ = 2;
  o.staircase = true;
  auto im = image(256, 256, 0);
  for (size_t p = 0; p < im.rgba.size() / 4; ++p)
    for (int c = 0; c < 3; ++c)
      im.rgba[p * 4 + c] = uint8_t((p * (c + 1) + p / 256) % 256);
  auto t = std::chrono::steady_clock::now();
  auto r = run(im, o);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count();
  std::cout << "Map art tests passed; 2x2 staircase + Stucki: " << ms << " ms\n";
}
