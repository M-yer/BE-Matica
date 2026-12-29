#include "guides.hpp"

#include <cmath>
#include <utility>

namespace bematica::guides {

namespace {

constexpr int kWorldMinY = -64;
constexpr int kWorldMaxY = 320;
constexpr int kStructureGridStep = 8;
constexpr float kStructureOutset = 0.015f;

bool finiteVec(const Vec3f &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

std::pair<int, int> gridStepRange(int orig, int sz, float camCoord, float radius) {
  const int minOff = static_cast<int>(std::floor(camCoord - radius)) - orig;
  const int maxOff = static_cast<int>(std::ceil(camCoord + radius)) - orig;
  int start = kStructureGridStep;
  if (minOff > kStructureGridStep)
    start = ((minOff + kStructureGridStep - 1) / kStructureGridStep) * kStructureGridStep;
  return {start, std::min(sz - 1, maxOff)};
}

}  // namespace

int chunkCoord(float worldCoord) { return static_cast<int>(std::floor(worldCoord / 16.0f)); }

bool clipSegmentToSphere(const Line &seg, const Vec3f &center, float radius, Line &out) {
  if (!(radius > 0.0f) || !std::isfinite(radius) || !finiteVec(seg.a) || !finiteVec(seg.b) || !finiteVec(center))
    return false;
  const double dx = static_cast<double>(seg.b.x) - seg.a.x;
  const double dy = static_cast<double>(seg.b.y) - seg.a.y;
  const double dz = static_cast<double>(seg.b.z) - seg.a.z;
  const double a = dx * dx + dy * dy + dz * dz;
  if (a < 1e-10) return false;
  const double fx = static_cast<double>(seg.a.x) - center.x;
  const double fy = static_cast<double>(seg.a.y) - center.y;
  const double fz = static_cast<double>(seg.a.z) - center.z;
  const double b = 2.0 * (fx * dx + fy * dy + fz * dz);
  const double r = static_cast<double>(radius);
  const double c = (fx * fx + fy * fy + fz * fz) - r * r;
  const double disc = b * b - 4.0 * a * c;
  if (disc < 0.0) return false;
  const double s = std::sqrt(disc);
  const double t0 = std::max(0.0, (-b - s) / (2.0 * a));
  const double t1 = std::min(1.0, (-b + s) / (2.0 * a));
  if (t1 - t0 <= 1e-5) return false;
  out.a = {static_cast<float>(seg.a.x + dx * t0), static_cast<float>(seg.a.y + dy * t0),
           static_cast<float>(seg.a.z + dz * t0)};
  out.b = {static_cast<float>(seg.a.x + dx * t1), static_cast<float>(seg.a.y + dy * t1),
           static_cast<float>(seg.a.z + dz * t1)};
  return true;
}

ChunkBorderLines buildChunkBorders(const Vec3f &cam, int distance) {
  ChunkBorderLines out;
  if (!finiteVec(cam)) return out;
  const int dist = clampDistance(distance);
  const int ccx = chunkCoord(cam.x), ccy = chunkCoord(cam.y), ccz = chunkCoord(cam.z);
  const int half = std::max(0, (dist - 8) / 16);
  const int gxMin = ccx - half, gxMax = ccx + 1 + half;
  const int gzMin = ccz - half, gzMax = ccz + 1 + half;
  const float xMin = static_cast<float>(gxMin * 16), xMax = static_cast<float>(gxMax * 16);
  const float zMin = static_cast<float>(gzMin * 16), zMax = static_cast<float>(gzMax * 16);

  const int yHalf = std::max(1, (dist + 15) / 16);
  int yMin = std::max(kWorldMinY, (ccy - yHalf) * 16);
  int yMax = std::min(kWorldMaxY, (ccy + 1 + yHalf) * 16);
  if (yMin >= yMax) {
    yMin = (ccy - 1) * 16;
    yMax = (ccy + 2) * 16;
  }
  const float fyMin = static_cast<float>(yMin), fyMax = static_cast<float>(yMax);

  out.current.reserve(4);
  const size_t xCount = static_cast<size_t>(gxMax - gxMin + 1);
  const size_t zCount = static_cast<size_t>(gzMax - gzMin + 1);
  const size_t yCount = static_cast<size_t>((yMax - yMin) / 16 + 1);
  out.primary.reserve(xCount * zCount + (xCount + zCount) * yCount);

  for (int gx = gxMin; gx <= gxMax; ++gx) {
    const float x = static_cast<float>(gx * 16);
    for (int gz = gzMin; gz <= gzMax; ++gz) {
      const float z = static_cast<float>(gz * 16);
      const bool isCurrent = (gx == ccx || gx == ccx + 1) && (gz == ccz || gz == ccz + 1);
      (isCurrent ? out.current : out.primary).push_back({{x, fyMin, z}, {x, fyMax, z}});
    }
  }

  for (int y = yMin; y <= yMax; y += 16) {
    const float fy = static_cast<float>(y);
    for (int gz = gzMin; gz <= gzMax; ++gz) {
      const float z = static_cast<float>(gz * 16);
      out.primary.push_back({{xMin, fy, z}, {xMax, fy, z}});
    }
    for (int gx = gxMin; gx <= gxMax; ++gx) {
      const float x = static_cast<float>(gx * 16);
      out.primary.push_back({{x, fy, zMin}, {x, fy, zMax}});
    }
  }

  const float cx0 = static_cast<float>(ccx * 16), cx1 = cx0 + 16.0f;
  const float cz0 = static_cast<float>(ccz * 16), cz1 = cz0 + 16.0f;
  const int syMin = std::max(yMin, (ccy - 1) * 16);
  const int syMax = std::min(yMax, (ccy + 2) * 16);
  if (syMin < syMax) {
    const float fsyMin = static_cast<float>(syMin), fsyMax = static_cast<float>(syMax);
    for (int d = 4; d < 16; d += 4) {
      const float dx = cx0 + static_cast<float>(d);
      const float dz = cz0 + static_cast<float>(d);
      out.subgrid.push_back({{dx, fsyMin, cz0}, {dx, fsyMax, cz0}});
      out.subgrid.push_back({{dx, fsyMin, cz1}, {dx, fsyMax, cz1}});
      out.subgrid.push_back({{cx0, fsyMin, dz}, {cx0, fsyMax, dz}});
      out.subgrid.push_back({{cx1, fsyMin, dz}, {cx1, fsyMax, dz}});
    }
    for (int y = syMin; y <= syMax; y += 4) {
      if (((y % 16) + 16) % 16 == 0) continue;  // subchunk lines are already in primary
      const float fy = static_cast<float>(y);
      out.subgrid.push_back({{cx0, fy, cz0}, {cx1, fy, cz0}});
      out.subgrid.push_back({{cx0, fy, cz1}, {cx1, fy, cz1}});
      out.subgrid.push_back({{cx0, fy, cz0}, {cx0, fy, cz1}});
      out.subgrid.push_back({{cx1, fy, cz0}, {cx1, fy, cz1}});
    }
  }
  return out;
}

StructureEdgeLines buildStructureEdges(const std::array<int, 3> &origin, const std::array<int, 3> &size,
                                       const Vec3f &cam, int distance) {
  StructureEdgeLines out;
  if (size[0] <= 0 || size[1] <= 0 || size[2] <= 0 || !finiteVec(cam)) return out;
  const float radius = static_cast<float>(clampDistance(distance));
  const float x0 = static_cast<float>(origin[0]) - kStructureOutset;
  const float y0 = static_cast<float>(origin[1]) - kStructureOutset;
  const float z0 = static_cast<float>(origin[2]) - kStructureOutset;
  const float x1 = static_cast<float>(origin[0] + size[0]) + kStructureOutset;
  const float y1 = static_cast<float>(origin[1] + size[1]) + kStructureOutset;
  const float z1 = static_cast<float>(origin[2] + size[2]) + kStructureOutset;

  // Reject the whole box cheaply when its nearest point is beyond `radius`.
  const float cx = std::clamp(cam.x, x0, x1) - cam.x;
  const float cy = std::clamp(cam.y, y0, y1) - cam.y;
  const float cz = std::clamp(cam.z, z0, z1) - cam.z;
  if (cx * cx + cy * cy + cz * cz > radius * radius) return out;

  auto emit = [&](std::vector<Line> &dst, const Vec3f &a, const Vec3f &b) {
    Line clipped;
    if (clipSegmentToSphere({a, b}, cam, radius, clipped)) dst.push_back(clipped);
  };

  const Vec3f p[8] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
                      {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}};
  static constexpr int kEdge[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                       {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  for (const auto &e : kEdge) emit(out.edges, p[e[0]], p[e[1]]);

  const auto [xStart, xEnd] = gridStepRange(origin[0], size[0], cam.x, radius);
  const auto [yStart, yEnd] = gridStepRange(origin[1], size[1], cam.y, radius);
  const auto [zStart, zEnd] = gridStepRange(origin[2], size[2], cam.z, radius);

  for (float fy : {y0, y1}) {
    if (std::fabs(fy - cam.y) > radius) continue;
    for (int dx = xStart; dx <= xEnd; dx += kStructureGridStep) {
      const float fx = static_cast<float>(origin[0] + dx);
      emit(out.grid, {fx, fy, z0}, {fx, fy, z1});
    }
    for (int dz = zStart; dz <= zEnd; dz += kStructureGridStep) {
      const float fz = static_cast<float>(origin[2] + dz);
      emit(out.grid, {x0, fy, fz}, {x1, fy, fz});
    }
  }
  for (float fz : {z0, z1}) {
    if (std::fabs(fz - cam.z) > radius) continue;
    for (int dx = xStart; dx <= xEnd; dx += kStructureGridStep) {
      const float fx = static_cast<float>(origin[0] + dx);
      emit(out.grid, {fx, y0, fz}, {fx, y1, fz});
    }
    for (int dy = yStart; dy <= yEnd; dy += kStructureGridStep) {
      const float fy = static_cast<float>(origin[1] + dy);
      emit(out.grid, {x0, fy, fz}, {x1, fy, fz});
    }
  }
  for (float fx : {x0, x1}) {
    if (std::fabs(fx - cam.x) > radius) continue;
    for (int dz = zStart; dz <= zEnd; dz += kStructureGridStep) {
      const float fz = static_cast<float>(origin[2] + dz);
      emit(out.grid, {fx, y0, fz}, {fx, y1, fz});
    }
    for (int dy = yStart; dy <= yEnd; dy += kStructureGridStep) {
      const float fy = static_cast<float>(origin[1] + dy);
      emit(out.grid, {fx, fy, z0}, {fx, fy, z1});
    }
  }
  return out;
}

}  // namespace bematica::guides
