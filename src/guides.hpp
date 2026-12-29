#pragma once

#include "mesh.hpp"

#include <algorithm>
#include <array>
#include <vector>

// Optional world guide lines (chunk borders and structure boundary edges), game-free so host tests cover them.
namespace bematica::guides {

constexpr int kMinDistance = 16;
constexpr int kMaxDistance = 128;
constexpr int kDefaultDistance = 48;

struct Settings {
  bool chunkBorders = false;
  bool structureEdges = false;
  int distance = kDefaultDistance;  // radius in blocks around the camera
  bool operator==(const Settings &) const = default;
  bool any() const { return chunkBorders || structureEdges; }
};

inline int clampDistance(int blocks) { return std::clamp(blocks, kMinDistance, kMaxDistance); }

// Floor division by 16 (negative coordinates map to the chunk below 0, e.g. -1 -> -1).
int chunkCoord(float worldCoord);

// Clips `seg` to the sphere of radius `radius` around `center`. Returns false if outside or degenerate.
bool clipSegmentToSphere(const Line &seg, const Vec3f &center, float radius, Line &out);

struct ChunkBorderLines {
  std::vector<Line> current;  // 4 corner verticals of the chunk containing the camera
  std::vector<Line> primary;  // surrounding chunk corners and 16-block subchunk horizontal lines
  std::vector<Line> subgrid;  // 4-block detail grid on the current chunk's walls near the camera
};

// Chunk grid centered on the camera's 16x16x16 subchunk. Any two camera positions in the same subchunk produce
// identical output, so callers can cache by (chunkCoord(cam.x), chunkCoord(cam.y), chunkCoord(cam.z), distance).
ChunkBorderLines buildChunkBorders(const Vec3f &cam, int distance);

struct StructureEdgeLines {
  std::vector<Line> edges;  // outer 12 edges of the structure box (clipped to `distance`)
  std::vector<Line> grid;   // 8-block face grid on the structure's outer planes (clipped to `distance`)
};

// Outer edges and 8-block face grid of the transformed structure box `[origin, origin + size]`, clipped to `distance`
// blocks around `cam`. Empty when `size` is non-positive or the box is further than `distance`.
StructureEdgeLines buildStructureEdges(const std::array<int, 3> &origin, const std::array<int, 3> &size,
                                       const Vec3f &cam, int distance);

}  // namespace bematica::guides
