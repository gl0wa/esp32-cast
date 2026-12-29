#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace esp32cast {
struct Receiver {
  uint32_t ip;
  std::string id, name;
};

struct ReceiverList {
  Receiver entries[20];
  int count = 0, selected = 0;
  bool centered = false;

  void add(uint32_t ip, int port, int capabilities, std::string id, std::string name) {
    if (!ip || port != 8009 || !(capabilities & 1) || count == 20) return;
    for (int i = 0; i < count; ++i)
      if (entries[i].ip == ip || (!id.empty() && entries[i].id == id)) return;
    entries[count++] = {ip, id, name};
  }

  void select(const std::string &preferred) {
    std::sort(entries, entries + count, [](const Receiver &a, const Receiver &b) {
      return a.name != b.name ? a.name < b.name : a.ip < b.ip;
    });
    selected = 0;
    for (int i = 0; i < count; ++i)
      if (!preferred.empty() && entries[i].id == preferred) selected = i;
    centered = false;
  }

  // One step per deflection, with a neutral position required after scanning or playing.
  bool move(int x, int y) {
    int axis = std::abs(y) > std::abs(x) ? y : x;
    if (std::abs(axis) < 300) centered = true;
    if (!centered || std::abs(axis) <= 650 || count < 2) return false;
    centered = false;
    selected = (selected + count + (axis > 0 ? 1 : -1)) % count;
    return true;
  }
};

}  // namespace esp32cast
