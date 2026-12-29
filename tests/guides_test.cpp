// Host-side test: guide line settings, sphere clipping, chunk borders and structure edge grids.
#include "guides.hpp"

#include <cmath>
#include <cstdio>
#include <limits>

using namespace bematica;
using namespace bematica::guides;

namespace {
int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)

bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
bool sameVec(const Vec3f &a, const Vec3f &b) { return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z); }
bool sameLine(const Line &a, const Line &b) { return sameVec(a.a, b.a) && sameVec(a.b, b.b); }
float dist3(const Vec3f &a, const Vec3f &b) {
  const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void testDefaultsAndCoords() {
  const Settings def;
  CHECK(!def.chunkBorders && !def.structureEdges && !def.any());
  CHECK(def.distance == kDefaultDistance);
  CHECK(clampDistance(0) == kMinDistance);
  CHECK(clampDistance(500) == kMaxDistance);
  CHECK(clampDistance(64) == 64);

  CHECK(chunkCoord(0.0f) == 0);
  CHECK(chunkCoord(15.99f) == 0);
  CHECK(chunkCoord(16.0f) == 1);
  CHECK(chunkCoord(-0.01f) == -1);
  CHECK(chunkCoord(-16.0f) == -1);
  CHECK(chunkCoord(-16.01f) == -2);
}

void testClipSegment() {
  Line out;
  // Fully inside.
  CHECK(clipSegmentToSphere({{1, 2, 3}, {4, 2, 3}}, {0, 0, 0}, 10.0f, out));
  CHECK(sameVec(out.a, {1, 2, 3}) && sameVec(out.b, {4, 2, 3}));

  // Fully outside.
  CHECK(!clipSegmentToSphere({{20, 0, 0}, {30, 0, 0}}, {0, 0, 0}, 10.0f, out));

  // Crossing sphere through center.
  CHECK(clipSegmentToSphere({{-50, 0, 0}, {50, 0, 0}}, {0, 0, 0}, 10.0f, out));
  CHECK(sameVec(out.a, {-10, 0, 0}) && sameVec(out.b, {10, 0, 0}));

  // One end inside, one end outside.
  CHECK(clipSegmentToSphere({{0, 0, 0}, {0, 25, 0}}, {0, 0, 0}, 10.0f, out));
  CHECK(sameVec(out.a, {0, 0, 0}) && sameVec(out.b, {0, 10, 0}));

  // Degenerate / tangent / invalid.
  CHECK(!clipSegmentToSphere({{0, 0, 0}, {0, 0, 0}}, {0, 0, 0}, 10.0f, out));
  CHECK(!clipSegmentToSphere({{-10, 10, 0}, {10, 10, 0}}, {0, 0, 0}, 10.0f, out));
  CHECK(!clipSegmentToSphere({{0, 0, 0}, {5, 0, 0}}, {0, 0, 0}, 0.0f, out));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(!clipSegmentToSphere({{nan, 0, 0}, {5, 0, 0}}, {0, 0, 0}, 10.0f, out));

  // Large world coordinates stay accurate.
  const Vec3f bigCenter{500000.0f, 64.0f, -300000.0f};
  CHECK(clipSegmentToSphere({{499900.0f, 64.0f, -300000.0f}, {500100.0f, 64.0f, -300000.0f}}, bigCenter, 16.0f, out));
  CHECK(near(out.a.x, 499984.0f, 0.05f) && near(out.b.x, 500016.0f, 0.05f));
}

void testChunkBorders() {
  // Distance 16: single chunk (4 current pillars, 0 outer pillars, horizontal grid at subchunk Y levels).
  const auto c16 = buildChunkBorders({5.2f, 70.0f, 11.8f}, 16);
  CHECK(c16.current.size() == 4);
  for (const Line &l : c16.current) {
    CHECK(near(l.a.x, l.b.x) && near(l.a.z, l.b.z));
    CHECK((near(l.a.x, 0.0f) || near(l.a.x, 16.0f)) && (near(l.a.z, 0.0f) || near(l.a.z, 16.0f)));
    CHECK(l.a.y < l.b.y);
  }
  CHECK(!c16.primary.empty() && !c16.subgrid.empty());

  // Negative chunk coordinates align to [-16, 0] x [-32, -16].
  const auto cNeg = buildChunkBorders({-3.5f, -40.0f, -18.1f}, 16);
  CHECK(cNeg.current.size() == 4);
  for (const Line &l : cNeg.current) {
    CHECK((near(l.a.x, -16.0f) || near(l.a.x, 0.0f)) && (near(l.a.z, -32.0f) || near(l.a.z, -16.0f)));
    CHECK(l.a.y >= -64.0f);  // clamped to Bedrock world bottom
  }
  // Subgrid never duplicates 16-block horizontal lines (including negative multiples of 16).
  for (const Line &l : cNeg.subgrid)
    if (near(l.a.y, l.b.y)) CHECK(static_cast<int>(std::lround(l.a.y)) % 16 != 0);

  // Caching invariant: any two positions inside the same 16x16x16 subchunk produce identical lines.
  const auto sameA = buildChunkBorders({16.1f, 64.2f, -15.9f}, 48);
  const auto sameB = buildChunkBorders({31.9f, 79.8f, -0.1f}, 48);
  CHECK(sameA.current.size() == sameB.current.size());
  CHECK(sameA.primary.size() == sameB.primary.size());
  CHECK(sameA.subgrid.size() == sameB.subgrid.size());
  for (size_t i = 0; i < sameA.primary.size(); ++i) CHECK(sameLine(sameA.primary[i], sameB.primary[i]));

  // Distance scales line count and stays cheap even at maximum distance (128 blocks).
  const auto c48 = buildChunkBorders({8.0f, 70.0f, 8.0f}, 48);
  const auto c128 = buildChunkBorders({8.0f, 70.0f, 8.0f}, 128);
  CHECK(c48.primary.size() > c16.primary.size());
  CHECK(c128.primary.size() > c48.primary.size());
  CHECK(c128.current.size() + c128.primary.size() + c128.subgrid.size() < 1200);

  // High altitude above world ceiling still yields valid lines.
  const auto cHigh = buildChunkBorders({0.0f, 400.0f, 0.0f}, 32);
  CHECK(cHigh.current.size() == 4 && cHigh.current[0].a.y < cHigh.current[0].b.y);

  // NaN camera is safe.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const auto cNan = buildChunkBorders({nan, 0.0f, 0.0f}, 48);
  CHECK(cNan.current.empty() && cNan.primary.empty() && cNan.subgrid.empty());
}

void testStructureEdges() {
  // Small structure fully inside distance: 12 outer edges, no interior 8-block grid.
  const auto small = buildStructureEdges({10, 64, 20}, {4, 5, 6}, {12.0f, 66.0f, 23.0f}, 48);
  CHECK(small.edges.size() == 12 && small.grid.empty());

  // 16x16x16 structure fully inside distance: 12 edges + 2 centerlines on each of the 6 faces = 12 grid lines.
  const auto box16 = buildStructureEdges({0, 64, 0}, {16, 16, 16}, {8.0f, 72.0f, 8.0f}, 48);
  CHECK(box16.edges.size() == 12 && box16.grid.size() == 12);

  // Structure completely outside distance: nothing drawn.
  const auto far = buildStructureEdges({0, 64, 0}, {16, 16, 16}, {200.0f, 64.0f, 200.0f}, 48);
  CHECK(far.edges.empty() && far.grid.empty());

  // Huge structure clipped to distance stays cheap and every endpoint lies within `distance`.
  const Vec3f cam{500.5f, 70.5f, 500.5f};
  const auto huge = buildStructureEdges({0, 64, 0}, {10000, 128, 10000}, cam, 32);
  CHECK(!huge.grid.empty());
  CHECK(huge.edges.size() + huge.grid.size() < 200);
  for (const Line &l : huge.edges) {
    CHECK(dist3(l.a, cam) <= 32.05f && dist3(l.b, cam) <= 32.05f);
  }
  for (const Line &l : huge.grid) {
    CHECK(dist3(l.a, cam) <= 32.05f && dist3(l.b, cam) <= 32.05f);
  }

  // Non-positive size is empty.
  CHECK(buildStructureEdges({0, 0, 0}, {0, 10, 10}, {0, 0, 0}, 48).edges.empty());
  CHECK(buildStructureEdges({0, 0, 0}, {10, -1, 10}, {0, 0, 0}, 48).edges.empty());
}

}  // namespace

int main() {
  testDefaultsAndCoords();
  testClipSegment();
  testChunkBorders();
  testStructureEdges();
  if (failures) return 1;
  std::printf("guides_test: ok\n");
  return 0;
}
