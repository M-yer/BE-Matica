#pragma once
#include "entity_model.hpp"

namespace bematica {

// RenderDragon's level callback has no GLES context. Bake the local pack texture
// into constant-colour strips once, when its retained selection-material mesh is built.
template <typename Emit> void modelPixels(const TextureAtlas &atlas, const Quad &q, const QuadUv &uv, Emit emit) {
  const auto *a = uv.uv[0], *b = uv.uv[1], *d = uv.uv[3];
  auto length = [&](const float *p) {
    return std::clamp(int(std::lround(std::hypot((p[0] - a[0]) * atlas.width, (p[1] - a[1]) * atlas.height))), 1, 64);
  };
  const int cols = length(d), rows = length(b);
  auto pixel = [&](int x, int y) {
    float s = (x + .5f) / cols, t = (y + .5f) / rows;
    int u = std::clamp(int((a[0] + s * (d[0] - a[0]) + t * (b[0] - a[0])) * atlas.width), 0, atlas.width - 1);
    int v = std::clamp(int((a[1] + s * (d[1] - a[1]) + t * (b[1] - a[1])) * atlas.height), 0, atlas.height - 1);
    return atlas.rgba.data() + 4 * (size_t(v) * atlas.width + u);
  };
  auto point = [&](int x, int y) {
    const float s = float(x) / cols, t = float(y) / rows;
    const auto &p = q.v[0], &u = q.v[3], &v = q.v[1];
    return Vec3f{p.x + s * (u.x - p.x) + t * (v.x - p.x), p.y + s * (u.y - p.y) + t * (v.y - p.y),
                 p.z + s * (u.z - p.z) + t * (v.z - p.z)};
  };
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < cols;) {
      const uint8_t *rgba = pixel(x, y);
      int end = x + 1;
      while (end < cols && std::memcmp(rgba, pixel(end, y), 4) == 0)
        ++end;
      if (rgba[3])
        emit(rgba, std::array{point(x, y), point(x, y + 1), point(end, y + 1), point(end, y)});
      x = end;
    }
}
} // namespace bematica
