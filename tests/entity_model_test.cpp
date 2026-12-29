#include "ghost_brackets.hpp"
#include "library.hpp"
#include "model_pixels.hpp"

#include <cassert>
#include <cstdio>
#include <filesystem>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "plutovg-stb-image-write.h"
#pragma GCC diagnostic pop

using namespace bematica;
namespace fs = std::filesystem;

namespace {
struct Canvas {
  static constexpr int size = 176;
  std::vector<uint8_t> rgb = std::vector<uint8_t>(size * size * 3, 45);
  std::vector<float> depth = std::vector<float>(size * size, -100.f);
  Vec3f project(Vec3f p) const {
    const float x = p.x - .5f, y = p.y - .5f, z = p.z - .5f;
    return {88 + 94 * (.5f * z - .86f * x), 88 - 94 * (.22f * x + .90f * y + .38f * z), -.45f * x + .44f * y - .78f * z};
  }
  void draw(const uint8_t *color, const std::array<Vec3f, 4> &points) {
    const auto a = project(points[0]), b = project(points[1]), d = project(points[3]);
    const float bx = b.x - a.x, by = b.y - a.y, dx = d.x - a.x, dy = d.y - a.y, det = bx * dy - by * dx;
    if (std::abs(det) < 1e-7f) return;
    const float x2 = b.x + d.x - a.x, y2 = b.y + d.y - a.y;
    const auto range = [](float a, float b, float c, float d) {
      return std::pair{std::max(0, int(std::floor(std::min({a, b, c, d})))),
                       std::min(size - 1, int(std::ceil(std::max({a, b, c, d}))))};
    };
    auto [xmin, xmax] = range(a.x, b.x, d.x, x2);
    auto [ymin, ymax] = range(a.y, b.y, d.y, y2);
    for (int y = ymin; y <= ymax; ++y)
      for (int x = xmin; x <= xmax; ++x) {
        const float px = x + .5f - a.x, py = y + .5f - a.y, s = (px * dy - py * dx) / det, t = (bx * py - by * px) / det;
        if (s < 0 || s > 1 || t < 0 || t > 1) continue;
        const int i = y * size + x;
        const float z = a.z + s * (b.z - a.z) + t * (d.z - a.z);
        if (z <= depth[i]) continue;
        depth[i] = z;
        for (int c = 0; c < 3; ++c)
          rgb[3 * i + c] = color[c];
      }
  }
};

nbt::Tag integer(int n) { return nbt::makeInt(nbt::Type::Int, n); }
nbt::Tag fields(std::initializer_list<std::pair<const char *, nbt::Tag>> values) {
  auto t = nbt::makeCompound();
  for (const auto &[key, v] : values)
    nbt::put(t, key, v);
  return t;
}
Structure sample(std::string name, nbt::Tag states, nbt::Tag actor) {
  Structure s;
  s.size = {1, 1, 1};
  s.palette.push_back({"minecraft:" + name, std::move(states)});
  s.layers[0] = {0};
  s.blockEntities[0] = std::move(actor);
  return s;
}

void check(const TextureResolver &r, const fs::path &dir, const std::string &label, Structure s) {
  const auto mesh = buildMesh(s, {}, {}, 1000, nullptr, &r);
  if (mesh.models.empty()) std::fprintf(stderr, "No model for %s\n", label.c_str());
  assert(mesh.models.size() == 1 && mesh.blocks.empty() && mesh.parts.empty());
  assert(mesh.quads.size() == mesh.uvs.size() && mesh.models[0].quadCount == mesh.quads.size());
  Canvas canvas;
  for (size_t i = 0; i < mesh.quads.size(); ++i)
    modelPixels(r.atlas(), mesh.quads[i], mesh.uvs[i], [&](auto px, const auto &vertices) {
      uint8_t color[3];
      for (int c = 0; c < 3; ++c)
        color[c] = static_cast<uint8_t>(px[c] * mesh.uvs[i].shade);
      canvas.draw(color, vertices);
    });
  assert(std::count_if(canvas.depth.begin(), canvas.depth.end(), [](float d) { return d > -99; }) > 30);
  assert(stbi_write_png((dir / (label + ".png")).c_str(), Canvas::size, Canvas::size, 3, canvas.rgb.data(), Canvas::size * 3));

  for (int rot = 0; rot < 4; ++rot)
    for (bool mirror : {false, true}) {
      const auto view = buildMesh(s, {}, View{rot, mirror}, 1000, nullptr, &r);
      assert(view.models.size() == 1 && view.quads.size() == mesh.quads.size());
      for (size_t i = 0; i < mesh.quads.size(); ++i)
        for (int k = 0; k < 4; ++k) {
          const int source = mirror ? (4 - k) % 4 : k;
          auto p = mesh.quads[i].v[source];
          if (mirror) p.x = 1 - p.x;
          for (int j = 0; j < rot; ++j)
            p = {1 - p.z, p.y, p.x};
          auto v = view.quads[i].v[k];
          assert(std::abs(p.x - v.x) + std::abs(p.y - v.y) + std::abs(p.z - v.z) < 1e-4f);
          assert(std::equal(mesh.uvs[i].uv[source], mesh.uvs[i].uv[source] + 2, view.uvs[i].uv[k]));
        }
    }
}

// Independent landmarks test the base placement before checking view transforms.
void checkFacing(const TextureResolver &resolver) {
  const Vec3f normal[] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
  auto along = [&](const Quad &q, int d) {
    float sum = 0;
    for (const auto &p : q.v)
      sum += (p.x - .5f) * normal[d].x + (p.y - .5f) * normal[d].y + (p.z - .5f) * normal[d].z;
    return sum / 4;
  };
  for (int d = 0; d < 6; ++d) {
    auto face = fields({{"facing_direction", integer(d)}});
    auto m = buildMesh(sample("shulker_box", {}, fields({{"facing", integer(d)}})), {}, {}, 200, nullptr, &resolver);
    assert(std::abs(along(m.quads.at(0), d) - .5f) < 1.e-5f); // top of the lid
    m = buildMesh(sample("frame", face, {}), {}, {}, 200, nullptr, &resolver);
    assert(along(m.quads.at(2), d) < -.4f); // backing against the support
    if (d < 2) continue;
    m = buildMesh(sample("chest", face, {}), {}, {}, 200, nullptr, &resolver);
    assert(along(m.quads.at(14), d) > .49f); // outside face of latch
    m = buildMesh(sample("spruce_wall_sign", face, {}), {}, {}, 200, nullptr, &resolver);
    assert(along(m.quads.at(2), d) < -.4f);
    m = buildMesh(sample("skeleton_skull", face, {}), {}, {}, 200, nullptr, &resolver);
    assert(std::abs(along(m.quads.at(2), d)) < 1.e-5f);
  }
}

void pairedPicture(const TextureResolver &r, const fs::path &dir, bool bed) {
  auto s = sample(bed ? "bed" : "chest", bed ? fields({{"direction", integer(2)}, {"head_piece_bit", integer(1)}}) : nbt::Tag{}, {});
  s.size = bed ? std::array{1, 1, 2} : std::array{2, 1, 1};
  s.layers[0] = {0, 0};
  if (bed) {
    s.palette.push_back({"minecraft:bed", fields({{"direction", integer(2)}, {"head_piece_bit", integer(0)}})});
    s.layers[0][1] = 1;
  } else {
    s.blockEntities[0] = fields({{"pairx", integer(1)}, {"pairz", integer(0)}});
    s.blockEntities[1] = fields({{"pairx", integer(0)}, {"pairz", integer(0)}});
  }
  auto m = buildMesh(s, {}, {}, 200, nullptr, &r);
  assert(m.models.size() == 2);
  Canvas canvas;
  for (size_t i = 0; i < m.quads.size(); ++i) {
    auto q = m.quads[i];
    for (auto &v : q.v)
      v = {.5f + (v.x - s.size[0] * .5f) * .72f, .5f + (v.y - .5f) * .72f, .5f + (v.z - s.size[2] * .5f) * .72f};
    modelPixels(r.atlas(), q, m.uvs[i], [&](const uint8_t *px, const auto &points) {
      uint8_t color[3];
      for (int c = 0; c < 3; ++c)
        color[c] = static_cast<uint8_t>(px[c] * m.uvs[i].shade);
      canvas.draw(color, points);
    });
  }
  assert(stbi_write_png((dir / (bed ? "bed-both.png" : "double-chest.png")).c_str(), Canvas::size, Canvas::size, 3, canvas.rgb.data(),
                        Canvas::size * 3));
}

} // namespace

int main(int argc, char **argv) {
  assert(argc >= 3);
  const fs::path dir = argv[2];
  fs::create_directories(dir);
  ResourcePack pack;
  TextureAtlas atlas;
  std::string error;
  std::vector<std::string> archives;
  std::string paths = argv[1];
  for (size_t pos = 0, next; pos < paths.size(); pos = next + 1) {
    next = paths.find(',', pos);
    archives.push_back(paths.substr(pos, next - pos));
    if (next == paths.npos) break;
  }
  assert(pack.open(archives, error) && buildAtlas(pack, "models", atlas, error));
  TextureResolver resolver(atlas);
  checkFacing(resolver);
  pairedPicture(resolver, dir, true);
  pairedPicture(resolver, dir, false);
  auto show = [&](std::string name, nbt::Tag states = {}, nbt::Tag actor = {}, std::string suffix = "") {
    check(resolver, dir, name + suffix, sample(name, std::move(states), std::move(actor)));
  };
  for (auto chest : {"chest", "trapped_chest", "ender_chest", "copper_chest", "waxed_exposed_copper_chest", "weathered_copper_chest",
                     "oxidized_copper_chest"}) {
    show(chest);
    if (std::string_view(chest) == "ender_chest") continue;
    for (int dx : {-1, 1})
      show(chest, {}, fields({{"pairx", integer(dx)}, {"pairz", integer(0)}}), dx < 0 ? "-right" : "-left");
  }
  for (auto dir : {"north", "south", "east", "west"})
    show("chest", fields({{"minecraft:cardinal_direction", nbt::makeString(dir)}}), {}, std::string("-") + dir);
  for (int d = 0; d < 6; ++d)
    show("undyed_shulker_box", {}, fields({{"facing", integer(d)}}), "-" + std::to_string(d));
  for (int color = 0; color < 16; ++color) {
    std::string dye = color == 8 ? "light_gray" : dyeNames[color];
    show(dye + "_shulker_box");
    for (int head : {0, 1})
      show("bed", fields({{"head_piece_bit", integer(head)}, {"direction", integer(2)}}), fields({{"color", integer(color)}}),
           "-" + dye + (head ? "-head" : "-foot"));
  }
  show("standing_sign");
  show("spruce_wall_sign", fields({{"facing_direction", integer(2)}}));
  show("birch_hanging_sign", fields({{"hanging", integer(1)}, {"attached_bit", integer(1)}}));
  show("oak_hanging_sign", fields({{"hanging", integer(0)}, {"facing_direction", integer(2)}}));
  for (int type = 0; type < 7; ++type)
    for (int d : {1, 2}) {
      auto yaw = nbt::Tag{};
      yaw.type = nbt::Type::Float;
      yaw.f = 135;
      show("skull", fields({{"facing_direction", integer(d)}}), fields({{"Rotation", yaw}, {"SkullType", integer(type)}}),
           "-" + std::to_string(type) + (d == 1 ? "-floor" : "-wall"));
    }
  for (auto frame : {"frame", "glow_frame"}) {
    const auto state = fields({{"facing_direction", integer(2)}});
    show(frame, state);
    for (auto id : {"diamond_sword", "stone"}) {
      auto item = fields({{"Name", nbt::makeString(std::string("minecraft:") + id)}});
      const auto zero = fields({{"Item", item}, {"ItemRotation", integer(0)}});
      auto step = nbt::Tag{};
      step.type = nbt::Type::Float;
      step.f = 45;
      const auto rotated = fields({{"Item", item}, {"ItemRotation", step}});
      auto a = buildMesh(sample(frame, state, zero), {}, {}, 100, nullptr, &resolver);
      auto b = buildMesh(sample(frame, state, rotated), {}, {}, 100, nullptr, &resolver);
      assert(a.quads.size() > 6 && b.quads.size() == a.quads.size());
      assert(std::abs(a.quads[6].v[0].x - b.quads[6].v[0].x) > 0.02);
      show(frame, state, zero, std::string("-") + id);
      show(frame, state, rotated, std::string("-") + id + "-45");
    }
  }
  Canvas brackets;
  size_t strips = 0;
  ghostBrackets({}, {}, .5f, [&](const auto &q) {
    const uint8_t blue[] = {97, 112, 232};
    brackets.draw(blue, q);
    ++strips;
  });
  assert(strips == 48 && brackets.depth[88 * Canvas::size + 88] < -99);
  assert(stbi_write_png((dir / "extension-arm.png").c_str(), Canvas::size, Canvas::size, 3, brackets.rgb.data(), Canvas::size * 3));
  for (int i = 3; i < argc; ++i) {
    Structure s;
    assert(loadStructureFile(argv[i], s, error));
    auto mesh = buildMesh(s, {}, {}, kMaxMeshQuads, nullptr, &resolver);
    assert(!mesh.truncated && !mesh.quads.empty() && mesh.uvs.size() == mesh.quads.size());
    std::printf("%s: %zu faces, %zu pack models, %zu sections\n", argv[i], mesh.quads.size(), mesh.models.size(),
                mesh.sections.size());
  }
  std::puts("entity_model_test: passed");
}
