#pragma once
#include "mesh.hpp"

namespace bematica {
template <typename Emit> void ghostBrackets(const std::array<int, 3> &cell, const Vec3f &cam, float pulse, Emit emit) {
  const float gap = 0.02f + 0.05f * pulse, size = 1 + 2 * gap;
  const float len = (0.22f + 0.05f * pulse) / size, width = 0.06f / size;
  static constexpr float kFace[6][4][3] = {
      // origin, U, V, outward normal (unit cube)
      {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, -1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
      {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, -1}}, {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
      {{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {-1, 0, 0}}, {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}, {1, 0, 0}}};
  const float base[3] = {cell[0] - gap - cam.x, cell[1] - gap - cam.y, cell[2] - gap - cam.z};
  auto at = [&](const float (*f)[3], float a, float b) {
    return Vec3f{base[0] + size * (f[0][0] + a * f[1][0] + b * f[2][0]), base[1] + size * (f[0][1] + a * f[1][1] + b * f[2][1]),
                 base[2] + size * (f[0][2] + a * f[1][2] + b * f[2][2])};
  };
  auto rect = [&](const float (*f)[3], float a0, float b0, float a1, float b1) {
    const std::array<Vec3f, 4> q = {at(f, a0, b0), at(f, a1, b0), at(f, a1, b1), at(f, a0, b1)};
    emit(q);
  };
  for (const auto &f : kFace)
    for (int cu = 0; cu < 2; ++cu)
      for (int cv = 0; cv < 2; ++cv) {
        const float a = cu, b = cv, da = cu ? -1.0f : 1.0f, db = cv ? -1.0f : 1.0f;
        rect(f, std::min(a, a + da * len), std::min(b, b + db * width), std::max(a, a + da * len), std::max(b, b + db * width));
        rect(f, std::min(a, a + da * width), std::min(b, b + db * len), std::max(a, a + da * width), std::max(b, b + db * len));
      }
}
} // namespace bematica
