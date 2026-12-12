// NDN TLV (Type-Length-Value) encoding helpers, NDN Packet Format v0.3.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ndn {
namespace tlv {

// TLV-TYPE numbers (Appendix A of the assignment / NDN spec v0.3)
enum : uint32_t {
  Interest = 0x05, Data = 0x06, Name = 0x07, GenericNameComponent = 0x08,
  Nonce = 0x0A, InterestLifetime = 0x0C, MustBeFresh = 0x12, MetaInfo = 0x14,
  Content = 0x15, SignatureInfo = 0x16, SignatureValue = 0x17, ContentType = 0x18,
  FreshnessPeriod = 0x19, SignatureType = 0x1B, CanBePrefix = 0x21, HopLimit = 0x22,
  // NDNLPv2 link layer
  LpPacket = 0x64, LpFragment = 0x50,
  // Our own link header fields. Types 800..959 with low 2 bits = 00 are
  // "ignore if unknown" in NDNLPv2, so NFD and other tools can still read the frame.
  LpSenderId = 0x0380, LpDestId = 0x0384,
};

// Size of a VAR-NUMBER on the wire.
inline size_t varSize(uint32_t v) { return v < 253 ? 1 : (v <= 0xFFFF ? 3 : 5); }
inline size_t nniSize(uint64_t v) {
  return v <= 0xFF ? 1 : v <= 0xFFFF ? 2 : v <= 0xFFFFFFFFull ? 4 : 8;
}

// Writes TLVs into a fixed buffer. ok() turns false on overflow (never writes out of bounds).
class Encoder {
 public:
  Encoder(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap), pos_(0), ok_(true) {}
  bool ok() const { return ok_; }
  size_t size() const { return pos_; }
  uint8_t* data() { return buf_; }

  void writeVar(uint32_t v);
  void writeBytes(const uint8_t* p, size_t n);
  void writeHeader(uint32_t type, size_t len) { writeVar(type); writeVar((uint32_t)len); }
  void writeTlv(uint32_t type, const uint8_t* value, size_t len) { writeHeader(type, len); writeBytes(value, len); }
  void writeEmpty(uint32_t type) { writeHeader(type, 0); }
  void writeNni(uint32_t type, uint64_t v);

 private:
  uint8_t* buf_;
  size_t cap_, pos_;
  bool ok_;
};

// Reads TLVs from a buffer.
class Decoder {
 public:
  Decoder(const uint8_t* buf, size_t len) : p_(buf), end_(buf + len), ok_(true) {}
  bool ok() const { return ok_; }
  bool atEnd() const { return p_ >= end_; }
  // Reads one TLV; value points into the buffer.
  bool read(uint32_t& type, const uint8_t*& value, size_t& len);
 private:
  bool readVar(uint32_t& v);
  const uint8_t* p_;
  const uint8_t* end_;
  bool ok_;
};

uint64_t decodeNni(const uint8_t* v, size_t len, bool& ok);

}  // namespace tlv
}  // namespace ndn
