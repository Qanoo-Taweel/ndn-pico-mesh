// Parses a topology string such as "A-B,A-C,B-D,C-D,D-E" and returns one node's neighbors.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ndn {

inline size_t neighborsFromTopology(const char* topo, char self, uint8_t* out, size_t cap) {
  size_t n = 0;
  for (const char* p = topo; p[0] && p[1] && p[2]; ) {
    char a = p[0], b = p[2];
    if (p[1] == '-') {
      char other = a == self ? b : (b == self ? a : 0);
      if (other && n < cap) out[n++] = (uint8_t)other;
      p += 3;
    } else {
      p++;
      continue;
    }
    while (*p == ',' || *p == ' ') p++;
  }
  return n;
}

}  // namespace ndn
