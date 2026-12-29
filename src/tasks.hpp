#pragma once
// Build tasks: a named set of structure file + position + rotation/mirror + layer view + progress, kept in tasks.txt
// next to settings.txt (one tab-separated line each). Pure logic, no game access, so the host tests cover it.
#include "mesh.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace bematica::tasks {

struct Task {
  std::string name, file;
  std::array<int, 3> origin{};
  View view;
  size_t built = 0, total = 0;  // progress when it was last saved
  bool operator==(const Task &o) const {
    return name == o.name && file == o.file && origin == o.origin && view.rotation == o.view.rotation && view.mirror == o.view.mirror &&
           view.layers == o.view.layers && view.layer == o.view.layer && built == o.built && total == o.total;
  }
};

inline std::string clean(std::string s) {
  for (char &c : s)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

inline std::string serialize(const std::vector<Task> &tasks) {
  std::ostringstream out;
  for (const auto &t : tasks)
    out << clean(t.name) << '\t' << clean(t.file) << '\t' << t.origin[0] << ',' << t.origin[1] << ',' << t.origin[2] << '\t'
        << t.view.rotation << '\t' << t.view.mirror << '\t' << static_cast<int>(t.view.layers) << '\t' << t.view.layer << '\t'
        << t.built << '\t' << t.total << '\n';
  return out.str();
}

// Lines that are damaged (wrong field count, no name or file) are skipped.
inline std::vector<Task> parse(const std::string &text) {
  std::vector<Task> tasks;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    std::vector<std::string> f;
    std::istringstream ls(line);
    for (std::string cell; std::getline(ls, cell, '\t');) f.push_back(cell);
    if (f.size() != 9 || f[0].empty() || f[1].empty()) continue;
    Task t{.name = f[0], .file = f[1]};
    if (std::sscanf(f[2].c_str(), "%d,%d,%d", &t.origin[0], &t.origin[1], &t.origin[2]) != 3) continue;
    t.view.rotation = std::clamp(std::atoi(f[3].c_str()), 0, 3);
    t.view.mirror = f[4] == "1";
    t.view.layers = static_cast<View::Layers>(std::clamp(std::atoi(f[5].c_str()), 0, 2));
    t.view.layer = std::max(0, std::atoi(f[6].c_str()));
    t.built = std::strtoull(f[7].c_str(), nullptr, 10);
    t.total = std::strtoull(f[8].c_str(), nullptr, 10);
    tasks.push_back(std::move(t));
  }
  return tasks;
}

inline std::vector<Task> load(const std::filesystem::path &path) {
  std::ifstream in(path);
  return parse(std::string(std::istreambuf_iterator<char>(in), {}));
}

inline void save(const std::filesystem::path &path, const std::vector<Task> &tasks) { std::ofstream(path) << serialize(tasks); }

// Adds the task, or replaces the one with the same name (case-insensitive). False when the name or file is empty.
inline bool put(std::vector<Task> &tasks, Task t) {
  t.name = clean(t.name), t.file = clean(t.file);
  if (t.name.empty() || t.file.empty()) return false;
  auto same = [&](const Task &o) {
    return std::equal(o.name.begin(), o.name.end(), t.name.begin(), t.name.end(),
                      [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
  };
  if (auto it = std::find_if(tasks.begin(), tasks.end(), same); it != tasks.end()) *it = std::move(t);
  else tasks.push_back(std::move(t));
  return true;
}

inline bool remove(std::vector<Task> &tasks, const std::string &name) {
  const auto it = std::find_if(tasks.begin(), tasks.end(), [&](const Task &t) { return t.name == name; });
  if (it == tasks.end()) return false;
  tasks.erase(it);
  return true;
}

}  // namespace bematica::tasks
