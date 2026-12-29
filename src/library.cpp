#include "library.hpp"
#include "blockmap.hpp"
#include "block_entity.hpp"
#include "itemmap.hpp"
#include "litematic.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <new>
#include <system_error>

namespace bematica {

namespace fs = std::filesystem;

std::vector<fs::path> findStructures(const std::vector<fs::path> &dirs, std::vector<fs::path> *unreadable) {
  constexpr int kMaxDepth = 3;  // subfolder levels: Download/<site>/<pack>/<sub>/x.litematic
  constexpr size_t kMaxEntries = 50000;  // stops a scan of a huge folder tree from hanging the menu
  std::vector<fs::path> files;
  for (const auto &dir : dirs) {
    std::error_code ec;
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    if (ec && unreadable) unreadable->push_back(dir);
    size_t seen = 0;
    for (fs::recursive_directory_iterator end; !ec && it != end && ++seen < kMaxEntries; it.increment(ec)) {
      const auto &p = it->path();
      const bool hidden = p.filename().string().starts_with('.');
      if (it->is_directory(ec)) {
        if (hidden || it.depth() >= kMaxDepth) it.disable_recursion_pending();
        continue;
      }
      const bool known = p.extension() == ".mcstructure" || p.extension() == ".litematic";
      const bool taken = std::any_of(files.begin(), files.end(), [&](const fs::path &f) { return f.filename() == p.filename(); });
      if (known && !hidden && !taken && it->is_regular_file(ec)) files.push_back(p);
    }
  }
  std::sort(files.begin(), files.end(), [](const fs::path &a, const fs::path &b) { return a.filename() < b.filename(); });
  return files;
}

bool checkStructurePath(const fs::path &file, const std::vector<fs::path> &roots, fs::path &canonical, std::string &error) {
  for (const auto &part : file)
    if (part == "..") return error = "path not allowed", false;
  std::error_code ec;
  const auto status = fs::symlink_status(file, ec);
  if (ec || !fs::is_regular_file(status)) return error = "not a regular file", false;
  if (file.extension() != ".mcstructure" && file.extension() != ".litematic")
    return error = "not a structure file", false;
  canonical = fs::canonical(file, ec);  // resolves symlinked folders on the way, so an escape shows up below
  if (ec) return error = "cannot resolve path", false;
  for (const auto &root : roots) {
    if (root.empty()) continue;
    const auto base = fs::canonical(root, ec);
    if (ec) continue;
    auto [b, f] = std::mismatch(base.begin(), base.end(), canonical.begin(), canonical.end());
    if (b == base.end() && f != canonical.end()) return true;  // strictly inside the root
  }
  return error = "outside the structure folders", false;
}

bool renameStructure(const fs::path &file, const std::string &newNameIn, const std::vector<fs::path> &roots,
                     fs::path &renamed, std::string &error) {
  fs::path from;
  if (!checkStructurePath(file, roots, from, error)) return false;
  std::string name = newNameIn;
  if (name.empty() || name.find_first_of("/\\") != std::string::npos || name.find('\0') != std::string::npos ||
      name.find("..") != std::string::npos || name.front() == '.' || name.size() > 200)
    return error = "invalid name", false;
  const auto ext = from.extension().string();
  if (fs::path(name).extension() != ext) name += ext;
  if (fs::path(name).filename() != fs::path(name) || fs::path(name).stem().empty()) return error = "invalid name", false;
  const auto to = from.parent_path() / name;
  std::error_code ec;
  if (fs::symlink_status(to, ec).type() != fs::file_type::not_found) return error = "a file with that name exists", false;
  fs::rename(from, to, ec);
  if (ec) return error = ec.message(), false;
  renamed = to;
  return true;
}

bool deleteStructure(const fs::path &file, const std::vector<fs::path> &roots, std::string &error) {
  fs::path target;
  if (!checkStructurePath(file, roots, target, error)) return false;
  std::error_code ec;
  if (!fs::remove(target, ec) || ec) return error = ec ? ec.message() : "could not delete", false;
  return true;
}

std::uintmax_t availableMemory() {
  std::ifstream in("/proc/meminfo");
  std::string key, unit;
  for (std::uintmax_t kb; in >> key >> kb;) {
    if (key == "MemAvailable:") return kb << 10;
    std::getline(in, unit);
  }
  return 0;
}

namespace {
bool readStructureBytes(const fs::path &file, std::vector<uint8_t> &data, size_t &budget, std::string &error,
                        size_t maxMemoryBytes) {
  std::error_code ec;
  const auto size = fs::file_size(file, ec);
  if (ec) {
    error = "cannot read file";
    return false;
  }
  if (size > kMaxStructureFileSize) {
    error = "file larger than 500 MB";
    return false;
  }
  const auto available = availableMemory();
  budget = maxMemoryBytes ? maxMemoryBytes : static_cast<size_t>(available / 3);
  // Reading needs the file plus the parsed blocks in memory. Android kills the game rather than failing an allocation.
  if (budget && size > budget) {
    error = "not enough free memory for this file (" + std::to_string(std::max<std::uintmax_t>(1, size >> 20)) +
            " MB). Close other apps or use a smaller one";
    return false;
  }
  std::ifstream in(file, std::ios::binary);
  try {
    data.resize(size);
  } catch (const std::bad_alloc &) {
    error = "not enough free memory for this file";
    return false;
  }
  if (size && !in.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size))) {
    error = "cannot read file";
    return false;
  }
  return true;
}
}  // namespace

bool loadStructureFile(const fs::path &file, Structure &out, std::string &error, size_t maxMemoryBytes) {
  std::vector<uint8_t> data;
  size_t budget = 0;
  if (!readStructureBytes(file, data, budget, error, maxMemoryBytes)) return false;
  if (file.extension() != ".litematic") return loadMcstructure(data, out, error, budget);
  LitematicInfo info;
  return loadLitematic(data, out, info, error, budget);
}

bool loadLitematicFile(const fs::path &file, Structure &out, LitematicInfo &info, std::string &error,
                       size_t maxMemoryBytes) {
  std::vector<uint8_t> data;
  size_t budget = 0;
  if (!readStructureBytes(file, data, budget, error, maxMemoryBytes)) return false;
  return loadLitematic(data, out, info, error, budget);
}

std::vector<Material> countMaterials(const Structure &s) {
  std::vector<size_t> perEntry(s.palette.size());
  for (const auto &layer : s.layers)
    for (int32_t idx : layer)
      if (idx >= 0) ++perEntry[idx];

  // Several palette entries can be the same block with different states (e.g. stair directions).
  std::vector<Material> out;
  for (size_t k = 0; k < s.palette.size(); ++k) {
    if (!perEntry[k]) continue;
    std::string name = s.palette[k].name;
    if (name.rfind("minecraft:", 0) == 0) name.erase(0, 10);
    if (name == "air" || name == "structure_void" || isPistonArm(name)) continue;
    auto it = std::find_if(out.begin(), out.end(), [&](const Material &m) { return m.name == name; });
    if (it == out.end()) {
      Material m;
      m.name = std::move(name);
      m.count = perEntry[k];
      out.push_back(std::move(m));
    } else {
      it->count += perEntry[k];
    }
  }
  std::sort(out.begin(), out.end(), [](const Material &a, const Material &b) {
    return a.count != b.count ? a.count > b.count : a.name < b.name;
  });
  return out;
}

std::vector<Material> materialProgress(const Structure &s, const std::array<int, 3> &origin, const View &view,
                                       bool visibleOnly, const std::unordered_set<uint64_t> &placed,
                                       const std::map<std::string, size_t> *inventory) {
  const size_t palSize = s.palette.size();
  std::vector<size_t> perEntry(palSize), builtPerEntry(palSize);
  View all = view;
  all.layers = View::Layers::All;
  const View &checkView = visibleOnly ? view : all;
  const SliceFilter filter = makeSliceFilter(s, checkView);
  if (filter.isAll()) {
    for (const auto &layer : s.layers)
      for (int32_t idx : layer)
        if (idx >= 0 && static_cast<size_t>(idx) < palSize) ++perEntry[idx];
  } else if (checkView.sliceBy == View::SliceBy::Material) {
    for (const auto &layer : s.layers)
      for (int32_t idx : layer)
        if (idx >= 0 && static_cast<size_t>(idx) < palSize && filter.showsPalette(idx)) ++perEntry[idx];
  } else {
    const SliceBounds b = sliceBounds(s, checkView);
    if (!b.empty()) {
      for (const auto &layer : s.layers) {
        if (layer.size() < s.volume()) continue;
        for (int x = b.x0; x <= b.x1; ++x)
          for (int y = b.y0; y <= b.y1; ++y) {
            const int32_t *row = &layer[s.index(x, y, 0)];
            for (int z = b.z0; z <= b.z1; ++z)
              if (const int32_t idx = row[z]; idx >= 0 && static_cast<size_t>(idx) < palSize) ++perEntry[idx];
          }
      }
    }
  }
  for (uint64_t key : placed) {
    const int32_t idx = expectedAt(s, origin, checkView, filter, unpackWorld(key));
    if (idx >= 0 && static_cast<size_t>(idx) < palSize) ++builtPerEntry[idx];
  }
  std::map<std::string, Material> byName;
  std::map<std::string, size_t> builtByName;
  for (size_t k = 0; k < palSize; ++k) {
    if (!perEntry[k] && !builtPerEntry[k]) continue;
    std::string name = s.palette[k].name;
    if (name.rfind("minecraft:", 0) == 0) name.erase(0, 10);
    if (name == "air" || name == "structure_void" || isPistonArm(name)) continue;
    if (perEntry[k]) byName[name].count += perEntry[k];
    if (builtPerEntry[k]) builtByName[name] += builtPerEntry[k];
  }
  std::vector<Material> out;
  out.reserve(byName.size());
  for (auto &[name, m] : byName) {
    m.name = name;
    const auto bit = builtByName.find(name);
    const size_t built = bit == builtByName.end() ? 0 : bit->second;
    m.missing = m.count - std::min(m.count, built);
    std::string item = itemmap::itemFor("minecraft:" + name);
    if (item.empty()) item = "minecraft:" + name;
    if (inventory) {
      m.haveKnown = true;
      if (const auto it = inventory->find(item); it != inventory->end()) m.have = it->second;
    }
    out.push_back(std::move(m));
  }
  std::sort(out.begin(), out.end(), [](const Material &a, const Material &b) {
    return a.count != b.count ? a.count > b.count : a.name < b.name;
  });
  return out;
}

void substituteBlock(Structure &s, const std::string &from, const BlockState &to) {
  const std::string full = "minecraft:" + from;
  if (!s.blockEntities.empty() && entityKind(from) != entityKind(to.name)) {
    std::erase_if(s.blockEntities, [&](const auto &entry) {
      const int32_t p = s.layers[0][entry.first];
      return p >= 0 && (s.palette[p].name == full || s.palette[p].name == from);
    });
  }
  for (auto &entry : s.palette) {
    if (entry.name != full && entry.name != from) continue;
    BlockState next = to;
    for (size_t k = 0; k < next.states.keys.size(); ++k)
      if (const nbt::Tag *old = entry.states.get(next.states.keys[k], next.states.items[k].type))
        next.states.items[k] = *old;
    entry = std::move(next);
  }
}

std::shared_ptr<const Structure> applySubstitutions(const std::shared_ptr<const Structure> &original,
                                                    const std::vector<std::pair<std::string, std::string>> &subs) {
  if (!original || subs.empty()) return original;
  auto copy = std::make_shared<Structure>(*original);
  const auto &blocks = BlockMap::bedrockBlocks();
  for (const auto &[from, to] : subs) {
    auto it = std::find_if(blocks.begin(), blocks.end(), [&](const BlockState &b) { return b.name == "minecraft:" + to; });
    // A held item missing from the table (a newer block) is used with no states.
    substituteBlock(*copy, from,
                    it != blocks.end() ? *it
                                       : BlockState{"minecraft:" + to, nbt::makeCompound(),
                                                    blocks.empty() ? 0 : blocks.front().version});
  }
  return copy;
}

bool needsFloor(const BlockState &b) {
  std::string_view name = b.name;
  if (name.starts_with("minecraft:")) name.remove_prefix(10);
  for (const std::string_view end : {"redstone_wire", "_repeater", "_comparator", "rail", "_carpet", "_pressure_plate", "snow_layer"})
    if (name.ends_with(end)) return true;
  if (name.ends_with("_button")) {
    const nbt::Tag *f = b.states.get("facing_direction");
    return f && f->i == 1;
  }
  if (name.ends_with("torch")) {
    const nbt::Tag *f = b.states.get("torch_facing_direction");
    return f && f->s == "top";
  }
  return false;
}

void unpowerBlocks(Structure &s) {
  for (auto &entry : s.palette) {
    const std::string placed = itemmap::placedForm(entry.name);
    if (placed == entry.name) continue;
    entry.name = placed;
    for (size_t k = 0; k < entry.states.keys.size(); ++k)
      if (entry.states.keys[k] == "output_lit_bit") entry.states.items[k].i = 0;
  }
}

FileLog &sessionLog() {
  static FileLog log;
  return log;
}

static constexpr std::string_view kSession = "=== BE-Matica session start ===";

void FileLog::open(const fs::path &path, std::string details, size_t maxBytes) {
  std::lock_guard lock(mu_);
  if (out_.is_open()) out_.close();
  path_ = path;
  details_ = std::move(details);
  if (path.empty()) return;
  maxBytes_ = std::max<size_t>(maxBytes, 128);
  std::error_code ec;
  if (path_.has_parent_path()) fs::create_directories(path_.parent_path(), ec);
  const auto existing = fs::file_size(path_, ec);
  written_ = ec ? 0 : static_cast<size_t>(existing);
  const std::string start = "\n" + std::string(kSession) + "\n" + details_ + "\n";
  if (written_ > 0 && written_ + start.size() > maxBytes_) rotateLocked();
  else out_.open(path_, std::ios::binary | std::ios::app);
  if (!out_.is_open()) return;
  out_ << start << std::flush;
  written_ += start.size();
}

void FileLog::rotateLocked() {
  if (out_.is_open()) out_.close();
  if (path_.empty()) return;
  fs::path backup = path_;
  backup += ".1";
  std::error_code ec;
  fs::rename(path_, backup, ec);
  if (ec) {
    fs::remove(backup, ec);
    ec.clear();
    fs::rename(path_, backup, ec);
    if (ec) return;
  }
  written_ = 0;
  out_.open(path_, std::ios::binary | std::ios::trunc);
}

void FileLog::write(char level, std::string_view message) {
  std::lock_guard lock(mu_);

  if (!out_.is_open()) return;
  const auto now = std::chrono::system_clock::now();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&tt, &tm);
  char prefix[40];
  const int n = std::snprintf(prefix, sizeof prefix, "%04d-%02d-%02d %02d:%02d:%02d.%03d [%c] ", tm.tm_year + 1900,
                              tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                              static_cast<int>(ms < 0 ? ms + 1000 : ms), level);
  const size_t lineBytes = (n > 0 ? static_cast<size_t>(n) : 0) + message.size() + 1;
  if (written_ > 0 && written_ + lineBytes > maxBytes_) rotateLocked();
  if (!out_.is_open()) return;
  if (n > 0 && static_cast<size_t>(n) < sizeof prefix) out_.write(prefix, n);
  out_.write(message.data(), static_cast<std::streamsize>(message.size()));
  out_.put('\n');
  out_.flush();
  written_ += lineBytes;
}

void FileLog::close() {
  std::lock_guard lock(mu_);
  if (out_.is_open()) out_.close();
  path_.clear();
}

// Read at most one export's worth, plus one byte to check the first line boundary.
static bool prependTail(const fs::path &path, std::string &tail, size_t limit) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  const std::streamoff size = in.tellg();
  if (size < 0) return false;
  const auto n = std::min<std::streamoff>(size, limit - tail.size());
  std::string bytes(n, '\0');
  if (!in.seekg(size - n) || !in.read(bytes.data(), n)) return false;
  tail.insert(0, bytes);
  return true;
}

std::string FileLog::save(const fs::path &downloads, std::time_t now) {
  constexpr size_t limit = 512u << 10;
  std::string report, tail;
  fs::path dataDir;
  {
    std::lock_guard lock(mu_);
    if (!out_.is_open() || !out_.flush()) return "Cannot write bematica.log";
    dataDir = path_.parent_path();
    report = details_ + "\n\n--- bematica.log ---\n";
    if (report.size() >= limit) return "Log header too large";
    const size_t budget = limit - report.size() + 1;
    if (!prependTail(path_, tail, budget)) return "Cannot read bematica.log";
    // Rotation can split a session across files.
    if (tail.size() < budget) {
      fs::path backup = path_;
      backup += ".1";
      prependTail(backup, tail, budget);
    }
  }
  const auto start = tail.find("\n" + std::string(kSession) + "\n");
  if (start != std::string::npos) {
    report.append(tail, start + 1);
  } else if (!tail.empty()) {
    static constexpr std::string_view kTrunc = "[... current session truncated to fit 512 KB ...]\n";
    if (report.size() + kTrunc.size() < limit) {
      report.append(kTrunc);
      const size_t avail = limit - report.size();
      size_t pos = tail.size() > avail ? tail.size() - avail : 0;
      if (pos > 0) {
        const auto nl = tail.find('\n', pos);
        if (nl != std::string::npos && nl + 1 < tail.size()) pos = nl + 1;
      }
      report.append(tail, pos);
    }
  }

  std::tm local{};
  localtime_r(&now, &local);
  char prefix[48];
  std::strftime(prefix, sizeof prefix, "BE-Matica-log-%Y%m%d-%H%M%S", &local);
  for (const auto &dir : {downloads, dataDir}) {
    if (dir.empty()) continue;
    for (int i = 0; i < 100; ++i) {
      const auto name = std::string(prefix) + (i ? "-" + std::to_string(i) : "") + ".txt";
      const auto path = dir / name;
      FILE *out = std::fopen(path.c_str(), "wx");
      if (!out) {
        if (errno == EEXIST) continue;
        break;
      }
      const bool ok = std::fwrite(report.data(), 1, report.size(), out) == report.size();
      if (std::fclose(out) == 0 && ok)
        return (dir == downloads ? "Saved to Downloads: " : "Downloads unavailable. Saved in BE-Matica data: ") + name;
      std::remove(path.c_str());
      break;
    }
  }
  return "Could not save log in Downloads or BE-Matica data";
}

}  // namespace bematica
