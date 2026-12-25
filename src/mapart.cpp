// Map art generator, inspired by the one in LHolo by MarmieQi (https://github.com/MarmieQi/LHolo).
#include "mapart.hpp"
#include "blockmap.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>

namespace bematica::mapart {
namespace {
using Vec = std::array<float, 3>;
using RGB = std::array<uint8_t, 3>;
const auto linear = [] {
  std::array<float, 256> lut{};
  for (int i = 0; i < 256; ++i) {
    float x = i / 255.f;
    lut[i] = x <= .04045f ? x / 12.92f : std::pow((x + .055f) / 1.055f, 2.4f);
  }
  return lut;
}();

Vec oklab(Vec v) {
  const auto [r, g, b] = v;
  float l = std::cbrt(.41222147f * r + .53633254f * g + .05144599f * b);
  float m = std::cbrt(.21190350f * r + .68069955f * g + .10739696f * b);
  float s = std::cbrt(.08830246f * r + .28171884f * g + .62997870f * b);
  return {.21045426f * l + .79361779f * m - .00407205f * s, 1.97799850f * l - 2.42859221f * m + .45059371f * s,
          .02590404f * l + .78277177f * m - .80867577f * s};
}

// Composite transparency over white in linear light before filtering.
Vec pixel(const Image &im, int x, int y) {
  const auto *p = &im.rgba[(size_t(y) * im.w + x) * 4];
  float a = p[3] / 255.f;
  return {1 - a + a * linear[p[0]], 1 - a + a * linear[p[1]], 1 - a + a * linear[p[2]]};
}

std::vector<Vec> resample(const Image &im, int w, int h, bool nearest) {
  double scale = std::min(double(im.w) / w, double(im.h) / h);
  double left = (im.w - w * scale) / 2, top = (im.h - h * scale) / 2;
  std::vector<Vec> pixels(w * h);
  for (int z = 0; z < h; ++z)
    for (int x = 0; x < w; ++x) {
      Vec &out = pixels[z * w + x];
      double x0 = left + x * scale, y0 = top + z * scale;
      if (nearest) {
        out = pixel(im, int(x0 + scale / 2), int(y0 + scale / 2));
        continue;
      }
      double x1 = std::min(x0 + scale, double(im.w)), y1 = std::min(y0 + scale, double(im.h));
      std::array<double, 3> sum{};
      for (int j = int(y0); j < y1; ++j)
        for (int i = int(x0); i < x1; ++i) {
          double weight =
              (std::min(x1, i + 1.) - std::max(x0, double(i))) * (std::min(y1, j + 1.) - std::max(y0, double(j)));
          Vec sample = pixel(im, i, j);
          for (int c = 0; c < 3; ++c)
            sum[c] += sample[c] * weight;
        }
      for (int c = 0; c < 3; ++c)
        out[c] = float(sum[c] / (scale * scale));
    }
  return pixels;
}

struct Tap {
  int dx, dz;
  float weight;
};
std::span<const Tap> kernel(Dither d) {
  static constexpr Tap fs[] = {{1, 0, 7.f / 16}, {-1, 1, 3.f / 16}, {0, 1, 5.f / 16}, {1, 1, 1.f / 16}};
  static constexpr Tap at[] = {{1, 0, .125}, {2, 0, .125}, {-1, 1, .125},
                               {0, 1, .125}, {1, 1, .125}, {0, 2, .125}};
  static constexpr Tap st[] = {{1, 0, 8.f / 42},  {2, 0, 4.f / 42}, {-2, 1, 2.f / 42}, {-1, 1, 4.f / 42},
                               {0, 1, 8.f / 42},  {1, 1, 4.f / 42}, {2, 1, 2.f / 42},  {-2, 2, 1.f / 42},
                               {-1, 2, 2.f / 42}, {0, 2, 4.f / 42}, {1, 2, 2.f / 42},  {2, 2, 1.f / 42}};
  switch (d) {
  case Dither::FloydSteinberg:
    return fs;
  case Dither::Atkinson:
    return at;
  case Dither::Stucki:
    return st;
  default:
    return {};
  }
}

struct Shade {
  int block, step;
  RGB rgb;
  Vec light, lab;
};
const BlockMap &blockMap() {
  static const auto map = [] {
    std::vector<std::string> names;
    for (auto &color : colors)
      for (auto name : {color.block, color.alternative})
        if (name) names.push_back(std::string("minecraft:") + name);
    return BlockMap::forBlocks(names);
  }();
  return map;
}
} // namespace

bool readPicture(const std::filesystem::path &path, Image &image, std::string &error) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  auto size = in.tellg();
  if (size < 8 || size > (64 << 20)) {
    error = "Choose a readable PNG or JPEG up to 64 MiB";
    return false;
  }
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  in.seekg(0);
  bool read = bool(in.read(reinterpret_cast<char *>(bytes.data()), size));
  bool png = std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) == 0;
  bool jpeg = bytes[0] == 255 && bytes[1] == 216;
  if (!read || (!png && !jpeg) || !decodeImage(bytes, image, 64u << 20)) {
    error = "Choose a valid PNG or JPEG up to 64 megapixels";
    return false;
  }
  return true;
}

bool generate(const Image &im, const Options &o, Result &result, std::string &error) {
  auto fail = [&](std::string msg) {
    error = std::move(msg);
    return false;
  };
  if (im.w <= 0 || im.h <= 0 || uint64_t(im.w) * im.h * 4 != im.rgba.size()) return fail("Invalid RGBA image");
  if (o.mapsX < 1 || o.mapsX > 4 || o.mapsZ < 1 || o.mapsZ > 4) return fail("Choose 1 to 4 maps per axis");
  const int w = o.mapsX * 128, h = o.mapsZ * 128, north = o.staircase ? 1 : 0;
  // Scale staircase height budget with free memory so the generated .mcstructure reloads safely under library.cpp's guard.
  size_t budget = o.maxFileBytes;
  if (!budget) {
    const auto avail = availableMemory();
    budget = avail ? std::clamp<size_t>(static_cast<size_t>(avail / 6), 8u << 20, 128u << 20) : (64u << 20);
  }
  budget = std::min<size_t>(budget, static_cast<size_t>(kMaxStructureFileSize));
  const uint64_t bytesPerLevel = 8ULL * w * (h + north);
  const size_t usable = budget > (64u << 10) ? budget - (64u << 10) : 0;
  const int levels = o.staircase ? std::clamp<int>(static_cast<int>(usable / bytesPerLevel), 1, 64) : 1;
  Result next;
  auto &s = next.structure;
  std::vector<Shade> shades;
  for (size_t i = 0; i < std::size(colors); ++i) {
    if (o.choices[i] == -1) continue;
    const auto &color = colors[i];
    if (o.choices[i] != 0 && (o.choices[i] != 1 || !color.alternative)) return fail("Invalid block choice");
    std::string name = std::string("minecraft:") + (o.choices[i] ? color.alternative : color.block);
    BlockState block;
    if (!blockMap().toBedrock(name, {}, block)) return fail("Missing Bedrock block: " + name);
    int id = int(s.palette.size());
    s.palette.push_back(std::move(block));
    for (int step = -north; step <= north; ++step) {
      int factor = step < 0 ? 180 : step > 0 ? 255 : 220;
      RGB rgb{};
      for (int c = 0; c < 3; ++c)
        rgb[c] = ((color.rgb >> (16 - 8 * c)) & 255) * factor / 255;
      Vec light{linear[rgb[0]], linear[rgb[1]], linear[rgb[2]]};
      shades.push_back({id, step, rgb, light, oklab(light)});
    }
  }
  if (shades.empty()) return fail("Enable at least one map color");

  auto pixels = resample(im, w, h, o.nearest);
  auto taps = kernel(o.dither);
  next.preview = {w, h, std::vector<uint8_t>(size_t(w) * h * 4, 255)};
  std::vector<int> heights(w * (h + north), levels / 2), blocks(w * (h + north));
  for (int z = 0; z < h; ++z) {
    const int dir = z % 2 ? -1 : 1;
    for (int k = 0; k < w; ++k) {
      int x = dir == 1 ? k : w - 1 - k, p = z * w + x, dst = p + north * w;
      int above = north ? heights[p] : 0;
      Vec target = pixels[p];
      for (float &v : target)
        v = std::clamp(v, 0.f, 1.f);
      Vec lab = oklab(target);
      float best = std::numeric_limits<float>::max();
      const Shade *pick = nullptr;
      for (const auto &shade : shades) {
        if (above + shade.step < 0 || above + shade.step >= levels) continue;
        float l = lab[0] - shade.lab[0], a = lab[1] - shade.lab[1], b = lab[2] - shade.lab[2];
        float distance = l * l + a * a + b * b;
        if (distance < best) {
          best = distance;
          pick = &shade;
        }
      }
      blocks[dst] = pick->block;
      heights[dst] = above + pick->step;
      if (north && z == 0) blocks[x] = pick->block;
      std::copy(pick->rgb.begin(), pick->rgb.end(), next.preview.rgba.begin() + 4 * p);
      for (auto t : taps) {
        int tx = x + t.dx * dir, tz = z + t.dz;
        if (tx < 0 || tx >= w || tz >= h) continue;
        for (int c = 0; c < 3; ++c)
          pixels[tz * w + tx][c] += (target[c] - pick->light[c]) * t.weight;
      }
    }
  }
  auto [lo, hi] = std::minmax_element(heights.begin(), heights.end());
  s.size = {w, *hi - *lo + 1, h + north};
  for (auto &layer : s.layers)
    layer.assign(s.volume(), -1);
  for (int z = 0; z < h + north; ++z)
    for (int x = 0; x < w; ++x) {
      int p = z * w + x;
      s.layers[0][s.index(x, heights[p] - *lo, z)] = blocks[p];
    }
  next.materials = countMaterials(s);
  result = std::move(next);
  return true;
}
} // namespace bematica::mapart
