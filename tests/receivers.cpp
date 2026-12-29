#include <cassert>

#include "ReceiverList.h"

int main() {
  esp32cast::ReceiverList list;
  list.add(0, 8009, 1, "bad", "No IPv4");
  list.add(1, 8009, 4, "audio", "Speaker");
  list.add(2, 32100, 1, "group", "Group");
  list.select("");
  assert(!list.count && !list.move(1000, 0));
  list.add(3, 8009, 5, "a", "Living room");
  list.add(4, 8009, 1, "a", "Duplicate");
  list.add(3, 8009, 1, "other", "Same address");
  list.add(5, 8009, 1, "b", "Bedroom");
  list.select("a");
  assert(list.count == 2 && list.selected == 1);
  assert(!list.move(0, 900));
  list.move(0, 0);
  assert(list.move(0, 900) && list.selected == 0);
  assert(!list.move(800, 0));
  list.move(0, 0);
  assert(list.move(-800, 0) && list.selected == 1);
  list.count = 0;
  list.add(6, 8009, 1, "a", "New name");
  list.select("a");
  assert(list.entries[list.selected].ip == 6 && !list.move(900, 0));
  list.select("missing");
  assert(list.selected == 0);
}
