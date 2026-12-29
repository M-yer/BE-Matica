#pragma once
#include "block_entity.hpp"
#include "mesh.hpp"
#include "texresolve.hpp"

namespace bematica {
struct ModelFace {
  Quad quad{};
  QuadUv texture{};
};

// Output in block-local sixteenths before the hologram view transform.
std::vector<ModelFace> entityModel(const BlockState &block, const nbt::Tag &actor, EntityKind kind,
                                   std::array<int64_t, 3> savedPosition, const TextureResolver &resolver);
} // namespace bematica
