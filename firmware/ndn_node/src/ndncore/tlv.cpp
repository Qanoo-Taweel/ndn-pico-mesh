#include "tlv.h"
#include <string.h>

namespace ndn {
namespace tlv {

void Encoder::writeVar(uint32_t v) {
  uint8_t tmp[5];
  size_t n;
  if (v < 253) { tmp[0] = (uint8_t)v; n = 1; }
  else if (v <= 0xFFFF) { tmp[0] = 253; tmp[1] = v >> 8; tmp[2] = v; n = 3; }
  else { tmp[0] = 254; tmp[1] = v >> 24; tmp[2] = v >> 16; tmp[3] = v >> 8; tmp[4] = v; n = 5; }
  writeBytes(tmp, n);
}

void Encoder::writeBytes(const uint8_t* p, size_t n) {
  if (!ok_ || pos_ + n > cap_) { ok_ = false; return; }
  if (n) memcpy(buf_ + pos_, p, n);
  pos_ += n;
}

void Encoder::writeNni(uint32_t type, uint64_t v) {
  size_t n = nniSize(v);
  uint8_t tmp[8];
  for (size_t i = 0; i < n; i++) tmp[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
  writeTlv(type, tmp, n);
}

bool Decoder::readVar(uint32_t& v) {
  if (p_ >= end_) return false;
  uint8_t b = *p_++;
  if (b < 253) { v = b; return true; }
  if (b == 253) {
    if (end_ - p_ < 2) return false;
    v = (uint32_t)p_[0] << 8 | p_[1]; p_ += 2; return true;
  }
  if (b == 254) {
    if (end_ - p_ < 4) return false;
    v = (uint32_t)p_[0] << 24 | (uint32_t)p_[1] << 16 | (uint32_t)p_[2] << 8 | p_[3];
    p_ += 4; return true;
  }
  return false;  // 8-byte lengths are never needed on a microcontroller
}

bool Decoder::read(uint32_t& type, const uint8_t*& value, size_t& len) {
  uint32_t l;
  if (!ok_ || !readVar(type) || !readVar(l) || (size_t)(end_ - p_) < l) { ok_ = false; return false; }
  value = p_;
  len = l;
  p_ += l;
  return true;
}

uint64_t decodeNni(const uint8_t* v, size_t len, bool& ok) {
  if (len != 1 && len != 2 && len != 4 && len != 8) { ok = false; return 0; }
  uint64_t r = 0;
  for (size_t i = 0; i < len; i++) r = (r << 8) | v[i];
  return r;
}

}  // namespace tlv
}  // namespace ndn
