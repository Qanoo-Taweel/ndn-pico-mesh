// The three NDN tables (PIT, FIB, CS) plus a Dead Nonce List. All fixed-size.
#pragma once
#include "ndn_config.h"
#include "packet.h"
#include "platform.h"

namespace ndn {

// ---------- PIT: Pending Interest Table ----------
struct PitInRecord {
  uint8_t face;      // neighbor id or FACE_APP
  uint32_t nonce;
};

struct PitEntry {
  bool used = false;
  Name name;
  bool canBePrefix = false;
  bool mustBeFresh = false;
  uint32_t createdMs = 0;
  uint32_t expiryMs = 0;
  PitInRecord in[PIT_MAX_IN];
  uint8_t nIn = 0;
  uint32_t outNonce = 0;      // nonce we forwarded upstream with
  uint8_t unicastTo = 0;      // 0 = flooded, otherwise next-hop id (self-learning)
  uint32_t forwardedMs = 0;   // when we sent it upstream (for RTT samples)
  uint32_t retryAtMs = 0;     // learning: flood again if no Data by then
  bool retried = false;
  uint8_t hopLimit = 0;       // value to put in forwarded Interests (already decremented)
  bool hasHopLimit = false;

  bool hasNonce(uint32_t n) const;
  int findIn(uint8_t face) const;
};

class Pit {
 public:
  PitEntry* find(const Interest& i);                     // same name + selectors
  PitEntry* insert(const Interest& i, uint32_t nowMs);  // nullptr if full
  void erase(PitEntry* e) { e->used = false; }
  size_t used() const;
  static constexpr size_t capacity() { return PIT_SIZE; }
  PitEntry* begin() { return entries_; }
  PitEntry* end() { return entries_ + PIT_SIZE; }
 private:
  PitEntry entries_[PIT_SIZE];
};

// ---------- FIB: Forwarding Information Base ----------
struct FibEntry {
  bool used = false;
  bool isStatic = false;
  Name prefix;
  uint8_t nexthop = 0;
  uint32_t updatedMs = 0;
  uint32_t srttMs = 0;    // smoothed RTT through this next hop (0 = unknown)
  uint32_t rttvarMs = 0;  // RTT variation (like TCP), used for the retry timer
};

class Fib {
 public:
  FibEntry* lpm(const Name& n, uint32_t nowMs);    // longest-prefix match, skips expired
  FibEntry* update(const Name& prefix, uint8_t nexthop, uint32_t nowMs, uint32_t rttMs, bool isStatic = false);
  bool remove(const Name& prefix);
  size_t used() const;
  static constexpr size_t capacity() { return FIB_SIZE; }
  void clear();
 private:
  FibEntry entries_[FIB_SIZE];
};

// ---------- CS: Content Store ----------
struct CsEntry {
  bool used = false;
  Name name;
  uint8_t wire[MAX_PACKET];
  size_t len = 0;
  uint32_t freshUntilMs = 0;
  uint32_t lastUseMs = 0;
};

class Cs {
 public:
  const CsEntry* find(const Interest& i, uint32_t nowMs);
  void insert(const Data& d, const uint8_t* wire, size_t len, uint32_t nowMs);  // LRU replacement
  size_t used() const;
  static constexpr size_t capacity() { return CS_SIZE; }
  void clear();
 private:
  CsEntry entries_[CS_SIZE];
};

// ---------- Dead Nonce List ----------
// Remembers (name, nonce) pairs after their PIT entry is gone, so late duplicate
// copies (very common on a broadcast medium) are still recognised and dropped.
class DeadNonceList {
 public:
  void add(const Name& n, uint32_t nonce, uint32_t nowMs);
  bool has(const Name& n, uint32_t nonce, uint32_t nowMs) const;
 private:
  struct Rec { uint32_t hash = 0, nonce = 0, timeMs = 0; bool used = false; };
  Rec recs_[DNL_SIZE];
  size_t next_ = 0;
};

}  // namespace ndn
