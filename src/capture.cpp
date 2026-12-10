#include "capture.hpp"

#include <algorithm>

namespace bematica {

Box boxOf(const std::array<int, 3> &a, const std::array<int, 3> &b) {
  Box box;
  for (int k = 0; k < 3; ++k) box.min[k] = std::min(a[k], b[k]), box.max[k] = std::max(a[k], b[k]);
  return box;
}

std::string checkBox(const Box &box) {
  const auto s = box.size();
  if (s[0] > kMaxCaptureSide || s[1] > kMaxCaptureSide || s[2] > kMaxCaptureSide)
    return "Too big: each side can be at most " + std::to_string(kMaxCaptureSide) + " blocks";
  if (box.volume() > kMaxCaptureVolume)
    return "Too big: " + std::to_string(box.volume()) + " blocks, the limit is " + std::to_string(kMaxCaptureVolume);
  return {};
}

Capture::Capture(const Box &box) : box_(box), indices_(box.volume(), -1) {}

bool Capture::step(const Reader &read, size_t budget) {
  const auto size = box_.size();
  for (; budget > 0 && next_ < indices_.size(); --budget, ++next_) {
    // The inverse of Structure::index: x outermost, then y, z fastest.
    const int z = static_cast<int>(next_ % size[2]), y = static_cast<int>(next_ / size[2] % size[1]),
              x = static_cast<int>(next_ / size[2] / size[1]);
    const int wx = box_.min[0] + x, wy = box_.min[1] + y, wz = box_.min[2] + z;
    const Cell cell = read(wx, wy, wz);
    if (!cell.loaded) {
      missing_.emplace(wx >> 4, wz >> 4);
      continue;
    }
    const auto [it, added] = idIndex_.try_emplace(cell.block, static_cast<int32_t>(ids_.size()));
    if (added) ids_.push_back(cell.block);
    indices_[next_] = it->second;
  }
  return next_ >= indices_.size();
}

Structure Capture::build(const std::function<BlockState(uintptr_t)> &describe) const {
  Structure s;
  s.size = box_.size();
  s.origin = box_.min;
  for (uintptr_t id : ids_) s.palette.push_back(describe(id));
  s.layers[0] = indices_;
  s.layers[1].assign(indices_.size(), -1);
  return s;
}

}  // namespace bematica
