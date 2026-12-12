// NDN Name, Interest, Data and the link-layer frame (NDNLPv2 LpPacket).
#pragma once
#include "ndn_config.h"
#include "tlv.h"

namespace ndn {

// A Name stored as the TLV-VALUE of the Name element (a list of name components).
class Name {
 public:
  Name() : len_(0) {}
  bool fromUri(const char* uri);                // "/mesh/A/temp/42"
  bool append(const uint8_t* comp, size_t n);   // add one GenericNameComponent
  bool append(const char* s);
  bool appendNumber(uint32_t n);                // decimal text, e.g. "42"
  bool setValue(const uint8_t* v, size_t n);    // from decoded TLV-VALUE
  size_t toUri(char* out, size_t cap) const;
  size_t componentCount() const;
  Name prefix(size_t nComps) const;             // first nComps components
  bool isPrefixOf(const Name& other) const;
  bool operator==(const Name& o) const;
  bool operator!=(const Name& o) const { return !(*this == o); }
  uint32_t hash() const;                        // FNV-1a over the bytes
  const uint8_t* value() const { return buf_; }
  size_t valueLen() const { return len_; }
  bool empty() const { return len_ == 0; }
  // Reads component i into (ptr,len). Returns false if out of range.
  bool component(size_t i, const uint8_t*& p, size_t& n) const;
 private:
  uint8_t buf_[MAX_NAME_LEN];
  size_t len_;
};

struct Interest {
  Name name;
  bool canBePrefix = false;
  bool mustBeFresh = false;
  uint32_t nonce = 0;
  uint32_t lifetimeMs = DEFAULT_LIFETIME_MS;
  bool hasHopLimit = false;
  uint8_t hopLimit = 0;

  // Encodes the whole Interest TLV. Returns bytes written, 0 on error.
  size_t encode(uint8_t* out, size_t cap) const;
  bool decode(const uint8_t* wire, size_t len);  // wire = full Interest TLV
};

struct Data {
  Name name;
  uint32_t freshnessMs = DEFAULT_FRESHNESS_MS;
  const uint8_t* content = nullptr;   // points into the wire buffer after decode
  size_t contentLen = 0;
  bool digestOk = false;              // set by decode(): DigestSha256 verified

  // Encodes Data with a DigestSha256 signature (SignatureType 0).
  size_t encode(uint8_t* out, size_t cap) const;
  bool decode(const uint8_t* wire, size_t len);
};

// Peeks the outer TLV-TYPE of a packet (Interest=0x05, Data=0x06).
uint32_t packetType(const uint8_t* wire, size_t len);

// Link frame: LpPacket { SenderId, DestId, Fragment{ Interest|Data } }.
// SenderId lets the neighbor filter work; DestId (0 = everyone) emulates unicast
// to a learned next hop on the shared multicast channel.
struct LinkFrame {
  uint8_t sender = 0;
  uint8_t dest = FACE_BROADCAST;
  const uint8_t* packet = nullptr;
  size_t packetLen = 0;

  static size_t encode(uint8_t sender, uint8_t dest, const uint8_t* pkt, size_t pktLen,
                       uint8_t* out, size_t cap);
  bool decode(const uint8_t* wire, size_t len);
};

}  // namespace ndn
