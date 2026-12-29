#include <cassert>
#include <string>

#include "WireCast.h"
int main() {
  using namespace wirecast;
  uint8_t bytes[1024];
  // Independent wire fixture with standard tags, varints and big endian length.
  const uint8_t expected[] = {0,   0,   0,  23, 8,   0,  18, 8,   's', 'e', 'n', 'd', 'e', 'r',
                              '-', '0', 26, 1,  'r', 34, 1,  'n', 40,  0,   50,  1,   'j'};
  size_t n = frame(bytes, sizeof bytes, "r", "n", "j");
  assert(n == sizeof expected && !memcmp(bytes, expected, n));
  for (size_t i = 0; i < n; ++i) assert(!frame(bytes, i, "r", "n", "j"));
  std::string json(280, 'x');
  n = frame(bytes, sizeof bytes, "receiver-0", "ns", json.c_str());
  assert(size_t(bytes[2]) * 256 + bytes[3] == n - 4);
  for (size_t len = 0; len < n - 4; len++) assert(!Message{}.parse(bytes + 4, len));
  Message m;
  assert(m.parse(bytes + 4, n - 4) && m.src.is("sender-0") && m.dst.is("receiver-0") &&
         m.ns.is("ns") && m.json.is(json.c_str()));
  bytes[5] = 1;
  assert(!Message{}.parse(bytes + 4, n - 4));
  uint8_t bad[] = {18, 255, 255, 255, 255, 32};
  assert(!Message{}.parse(bad, sizeof bad));
}
