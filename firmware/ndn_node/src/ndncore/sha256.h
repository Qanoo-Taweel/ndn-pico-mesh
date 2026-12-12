// Small SHA-256 (public-domain style implementation) used for DigestSha256 signatures.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ndn {

class Sha256 {
 public:
  Sha256() { reset(); }
  void reset();
  void update(const uint8_t* data, size_t len);
  void finish(uint8_t out[32]);
  static void hash(const uint8_t* data, size_t len, uint8_t out[32]) {
    Sha256 s; s.update(data, len); s.finish(out);
  }
 private:
  void block(const uint8_t* p);
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t bufLen_;
  uint64_t total_;
};

}  // namespace ndn
