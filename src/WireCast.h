#pragma once
#include <stdint.h>
#include <string.h>

// CastMessage (proto2), string payload subset. Prefix counts body bytes only.
namespace wirecast {
struct Writer {
  uint8_t *p;
  size_t left;
  bool number(uint32_t n) {
    do {
      if (!left) return false;
      *p++ = (n & 127) | (n > 127 ? 128 : 0);
      --left;
      n >>= 7;
    } while (n);
    return true;
  }
  bool field(unsigned key, const char *s) {
    size_t n = strlen(s);
    if (!number(key) || !number(n) || n > left) return false;
    memcpy(p, s, n);
    p += n;
    left -= n;
    return true;
  }
};
inline size_t frame(uint8_t *buf, size_t cap, const char *dst, const char *ns, const char *json) {
  if (cap < 4) return 0;
  Writer w{buf + 4, cap - 4};
  if (!(w.number(8) && w.number(0) && w.field(18, "sender-0") && w.field(26, dst) &&
        w.field(34, ns) && w.number(40) && w.number(0) && w.field(50, json)))
    return 0;
  size_t n = cap - w.left;
  for (int i = 0; i < 4; i++) buf[i] = (n - 4) >> (24 - 8 * i);
  return n;
}
struct Slice {
  const uint8_t *p = nullptr;
  size_t n = 0;
  bool is(const char *s) const { return n == strlen(s) && n && !memcmp(p, s, n); }
};
inline bool number(const uint8_t *&p, const uint8_t *end, uint32_t &v) {
  v = 0;
  for (int i = 0; i <= 28 && p < end; i += 7) {
    uint8_t b = *p++;
    if (i == 28 && b > 15) return false;
    v |= uint32_t(b & 127) << i;
    if (!(b & 128)) return true;
  }
  return false;
}
struct Message {
  Slice src, dst, ns, json;
  bool parse(const uint8_t *p, size_t n) {
    *this = Message{};
    const uint8_t *end = p + n;
    unsigned seen = 0;
    while (p < end) {
      uint32_t key, v;
      if (!number(p, end, key) || key < 8) return false;
      if ((key & 7) == 0) {
        if (!number(p, end, v)) return false;
        if (key == 8 || key == 40) {
          if (v) return false;
          seen |= key == 8 ? 1 : 2;
        }
      } else if ((key & 7) == 2) {
        if (!number(p, end, v) || v > size_t(end - p)) return false;
        Slice *s = key == 18   ? &src
                   : key == 26 ? &dst
                   : key == 34 ? &ns
                   : key == 50 ? &json
                               : nullptr;
        if (s) {
          s->p = p;
          s->n = v;
        }
        p += v;
      } else
        return false;
    }
    return seen == 3 && src.n && dst.n && ns.n && json.n;
  }
};
}  // namespace wirecast
