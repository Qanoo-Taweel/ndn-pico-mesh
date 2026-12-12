#include "tables.h"
#include <string.h>

namespace ndn {

bool PitEntry::hasNonce(uint32_t n) const {
  if (outNonce == n) return true;
  for (uint8_t i = 0; i < nIn; i++) if (in[i].nonce == n) return true;
  return false;
}

int PitEntry::findIn(uint8_t face) const {
  for (uint8_t i = 0; i < nIn; i++) if (in[i].face == face) return i;
  return -1;
}

PitEntry* Pit::find(const Interest& i) {
  for (auto& e : entries_)
    if (e.used && e.canBePrefix == i.canBePrefix && e.mustBeFresh == i.mustBeFresh && e.name == i.name)
      return &e;
  return nullptr;
}

PitEntry* Pit::insert(const Interest& i, uint32_t nowMs) {
  for (auto& e : entries_) {
    if (!e.used) {
      e = PitEntry();
      e.used = true;
      e.name = i.name;
      e.canBePrefix = i.canBePrefix;
      e.mustBeFresh = i.mustBeFresh;
      e.createdMs = nowMs;
      e.expiryMs = nowMs + i.lifetimeMs;
      return &e;
    }
  }
  return nullptr;
}

size_t Pit::used() const {
  size_t n = 0;
  for (auto& e : entries_) n += e.used;
  return n;
}

FibEntry* Fib::lpm(const Name& n, uint32_t nowMs) {
  FibEntry* best = nullptr;
  for (auto& e : entries_) {
    if (!e.used) continue;
    if (!e.isStatic && timeReached(nowMs, e.updatedMs + FIB_LIFETIME_MS)) { e.used = false; continue; }
    if (e.prefix.isPrefixOf(n) && (!best || e.prefix.valueLen() > best->prefix.valueLen())) best = &e;
  }
  return best;
}

FibEntry* Fib::update(const Name& prefix, uint8_t nexthop, uint32_t nowMs, uint32_t rttMs, bool isStatic) {
  FibEntry* slot = nullptr;
  for (auto& e : entries_) if (e.used && e.prefix == prefix) { slot = &e; break; }
  if (slot && slot->nexthop != nexthop) { slot->srttMs = 0; slot->rttvarMs = 0; }  // new path: forget old RTT
  if (!slot) {
    for (auto& e : entries_) if (!e.used) { slot = &e; break; }
    if (!slot) {  // full: replace the oldest learned entry
      for (auto& e : entries_)
        if (!e.isStatic && (!slot || (int32_t)(e.updatedMs - slot->updatedMs) < 0)) slot = &e;
      if (!slot) return nullptr;
    }
    *slot = FibEntry();
    slot->used = true;
    slot->prefix = prefix;
  }
  slot->nexthop = nexthop;
  slot->updatedMs = nowMs;
  slot->isStatic = slot->isStatic || isStatic;
  if (rttMs) {
    if (!slot->srttMs) { slot->srttMs = rttMs; slot->rttvarMs = rttMs / 2; }
    else {
      uint32_t diff = slot->srttMs > rttMs ? slot->srttMs - rttMs : rttMs - slot->srttMs;
      slot->rttvarMs = (slot->rttvarMs * 3 + diff) / 4;
      slot->srttMs = (slot->srttMs * 7 + rttMs) / 8;
    }
  }
  return slot;
}

bool Fib::remove(const Name& prefix) {
  for (auto& e : entries_)
    if (e.used && e.prefix == prefix) { e.used = false; return true; }
  return false;
}

size_t Fib::used() const {
  size_t n = 0;
  for (auto& e : entries_) n += e.used;
  return n;
}

void Fib::clear() { for (auto& e : entries_) e.used = false; }

const CsEntry* Cs::find(const Interest& i, uint32_t nowMs) {
  for (auto& e : entries_) {
    if (!e.used) continue;
    bool match = i.canBePrefix ? i.name.isPrefixOf(e.name) : (i.name == e.name);
    if (!match) continue;
    if (i.mustBeFresh && timeReached(nowMs, e.freshUntilMs)) continue;
    e.lastUseMs = nowMs;
    return &e;
  }
  return nullptr;
}

void Cs::insert(const Data& d, const uint8_t* wire, size_t len, uint32_t nowMs) {
  if (len > MAX_PACKET) return;
  CsEntry* slot = nullptr;
  for (auto& e : entries_) if (e.used && e.name == d.name) { slot = &e; break; }
  if (!slot) for (auto& e : entries_) if (!e.used) { slot = &e; break; }
  if (!slot) {  // least recently used
    for (auto& e : entries_) if (!slot || (int32_t)(e.lastUseMs - slot->lastUseMs) < 0) slot = &e;
  }
  slot->used = true;
  slot->name = d.name;
  memcpy(slot->wire, wire, len);
  slot->len = len;
  slot->freshUntilMs = nowMs + d.freshnessMs;
  slot->lastUseMs = nowMs;
}

size_t Cs::used() const {
  size_t n = 0;
  for (auto& e : entries_) n += e.used;
  return n;
}

void Cs::clear() { for (auto& e : entries_) e.used = false; }

void DeadNonceList::add(const Name& n, uint32_t nonce, uint32_t nowMs) {
  Rec& r = recs_[next_];
  r.used = true; r.hash = n.hash(); r.nonce = nonce; r.timeMs = nowMs;
  next_ = (next_ + 1) % DNL_SIZE;
}

bool DeadNonceList::has(const Name& n, uint32_t nonce, uint32_t nowMs) const {
  uint32_t h = n.hash();
  for (auto& r : recs_)
    if (r.used && r.nonce == nonce && r.hash == h && !timeReached(nowMs, r.timeMs + DNL_LIFETIME_MS))
      return true;
  return false;
}

}  // namespace ndn
