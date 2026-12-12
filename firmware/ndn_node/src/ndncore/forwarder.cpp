#include "forwarder.h"
#include <stdio.h>
#include <string.h>

namespace ndn {

Forwarder::Forwarder(Platform& p, uint8_t selfId) : p_(p), self_(selfId) {
  nextStatMs_ = p_.nowMs() + STAT_PERIOD_MS;
}

void Forwarder::setNeighbors(const uint8_t* ids, size_t n) {
  nNeighbors_ = n > MAX_NEIGHBORS ? MAX_NEIGHBORS : n;
  memcpy(neighbors_, ids, nNeighbors_);
}

bool Forwarder::isNeighbor(uint8_t id) const {
  for (size_t i = 0; i < nNeighbors_; i++) if (neighbors_[i] == id) return true;
  return false;
}

void Forwarder::registerProducer(const Name& prefix, ProducerApp* app) {
  if (nProducers_ >= MAX_PRODUCERS) return;
  prodPrefix_[nProducers_] = prefix;
  prodApp_[nProducers_] = app;
  nProducers_++;
}

bool Forwarder::addStaticRoute(const Name& prefix, uint8_t nexthop) {
  return fib_.update(prefix, nexthop, p_.nowMs(), 0, true) != nullptr;
}

// ---------------- logging ----------------
// CSV columns: t_ms,node,event,pkt,name,peer,nonce,info
void Forwarder::log(const char* event, const char* pkt, const Name* name, int peer,
                    uint32_t nonce, const char* info) {
  char uri[128] = "";
  if (name) name->toUri(uri, sizeof(uri));
  char peerStr[4] = "";
  if (peer == FACE_APP) strcpy(peerStr, "app");
  else if (peer == FACE_BROADCAST) strcpy(peerStr, "*");
  else if (peer > 0) { peerStr[0] = (char)peer; peerStr[1] = 0; }
  char nonceStr[12] = "";
  if (nonce) snprintf(nonceStr, sizeof(nonceStr), "%08lx", (unsigned long)nonce);
  char line[448];
  snprintf(line, sizeof(line), "%lu,%c,%s,%s,%s,%s,%s,%s", (unsigned long)p_.nowMs(), (char)self_,
           event, pkt ? pkt : "", uri, peerStr, nonceStr, info ? info : "");
  p_.logLine(line);
}

void Forwarder::logStats() {
  char info[320];
  snprintf(info, sizeof(info),
           "pit=%u/%u;pit_peak=%u;fib=%u/%u;cs=%u/%u;txq=%u/%u;txq_peak=%u;heap=%ld;strategy=%s;cs_on=%d;"
           "rxI=%lu;rxD=%lu;txI=%lu;txD=%lu;dup=%lu;unsol=%lu;hop=%lu;cshit=%lu;agg=%lu;exp=%lu;retry=%lu",
           (unsigned)pit_.used(), (unsigned)PIT_SIZE, (unsigned)stats_.pitPeak, (unsigned)fib_.used(),
           (unsigned)FIB_SIZE, (unsigned)cs_.used(), (unsigned)CS_SIZE, (unsigned)txQueueUsed(),
           (unsigned)TXQ_SIZE, (unsigned)stats_.txqPeak,
           (long)p_.freeHeap(), strategy_ == Strategy::Flooding ? "flood" : "learn", csEnabled_ ? 1 : 0,
           (unsigned long)stats_.rxInterest, (unsigned long)stats_.rxData,
           (unsigned long)stats_.txInterest, (unsigned long)stats_.txData,
           (unsigned long)stats_.dropDuplicate, (unsigned long)stats_.dropUnsolicited,
           (unsigned long)stats_.dropHopLimit, (unsigned long)stats_.csHit,
           (unsigned long)stats_.pitAggregated, (unsigned long)stats_.pitExpired,
           (unsigned long)stats_.unicastRetries);
  log("STAT", "", nullptr, -1, 0, info);
}

size_t Forwarder::txQueueUsed() const {
  size_t n = 0;
  for (auto& t : txq_) n += t.used;
  return n;
}

// ---------------- receive path ----------------

void Forwarder::onFrame(const uint8_t* frame, size_t len) {
  if (failed_) return;
  LinkFrame lf;
  if (!lf.decode(frame, len)) { stats_.dropBadPacket++; log("DROP", "", nullptr, -1, 0, "bad_frame"); return; }
  if (lf.sender == self_) return;  // our own multicast echo
  // Neighbor filter: emulates radio range on a network where everyone hears everyone.
  if (!isNeighbor(lf.sender)) {
    stats_.dropFiltered++;
    if (verbose_) log("FILTER", "", nullptr, lf.sender, 0, "not_neighbor");
    return;
  }
  // Emulated unicast: frames addressed to another neighbor are ignored.
  if (lf.dest != FACE_BROADCAST && lf.dest != self_) {
    stats_.dropNotForMe++;
    if (verbose_) log("FILTER", "", nullptr, lf.sender, 0, "not_for_me");
    return;
  }
  uint32_t t = packetType(lf.packet, lf.packetLen);
  if (t == tlv::Interest) {
    Interest i;
    if (!i.decode(lf.packet, lf.packetLen)) { stats_.dropBadPacket++; log("DROP", "I", nullptr, lf.sender, 0, "bad_interest"); return; }
    processInterest(lf.sender, i);
  } else if (t == tlv::Data) {
    Data d;
    if (!d.decode(lf.packet, lf.packetLen)) { stats_.dropBadPacket++; log("DROP", "D", nullptr, lf.sender, 0, "bad_data"); return; }
    processData(lf.sender, d, lf.packet, lf.packetLen);
  } else {
    stats_.dropBadPacket++;
  }
}

bool Forwarder::expressInterest(Interest& interest) {
  if (failed_) return false;
  if (interest.nonce == 0) interest.nonce = p_.random32() | 1;
  if (!interest.hasHopLimit) { interest.hasHopLimit = true; interest.hopLimit = DEFAULT_HOP_LIMIT; }
  processInterest(FACE_APP, interest);
  return true;
}

void Forwarder::putData(const Data& data) {
  uint8_t wire[MAX_PACKET];
  size_t n = data.encode(wire, sizeof(wire));
  if (!n) { log("DROP", "D", &data.name, FACE_APP, 0, "encode_failed"); return; }
  Data d;
  d.decode(wire, n);
  processData(FACE_APP, d, wire, n);
}

void Forwarder::processInterest(uint8_t face, Interest& interest) {
  uint32_t now = p_.nowMs();
  char info[48];
  if (face != FACE_APP) {
    stats_.rxInterest++;
    snprintf(info, sizeof(info), "hop=%d", interest.hasHopLimit ? interest.hopLimit : -1);
    log("RX", "I", &interest.name, face, interest.nonce, info);
    // G4: HopLimit 0 is never forwarded; decrement on receipt.
    if (interest.hasHopLimit) {
      if (interest.hopLimit == 0) {
        stats_.dropHopLimit++;
        log("DROP", "I", &interest.name, face, interest.nonce, "hop_limit");
        return;
      }
      interest.hopLimit--;
    }
    // G4: duplicate name+nonce (loop or a second copy heard over the broadcast medium).
    PitEntry* dupE = pit_.find(interest);
    if ((dupE && dupE->hasNonce(interest.nonce)) || dnl_.has(interest.name, interest.nonce, now)) {
      stats_.dropDuplicate++;
      log("DROP", "I", &interest.name, face, interest.nonce, "duplicate_nonce");
      return;
    }
  } else {
    log("APP_TX", "I", &interest.name, FACE_APP, interest.nonce, "");
  }

  // Content Store
  if (csEnabled_) {
    const CsEntry* hit = cs_.find(interest, now);
    if (hit) {
      stats_.csHit++;
      log("CS_HIT", "I", &interest.name, face, interest.nonce, "");
      dnl_.add(interest.name, interest.nonce, now);
      if (face == FACE_APP) {
        Data d;
        if (d.decode(hit->wire, hit->len) && consumer_) consumer_->onData(d);
      } else {
        enqueue(face, hit->wire, hit->len, false);
      }
      return;
    }
    stats_.csMiss++;
  }

  // PIT
  PitEntry* e = pit_.find(interest);
  if (e) {
    int idx = e->findIn(face);
    if (idx < 0) {
      if (e->nIn < PIT_MAX_IN) { e->in[e->nIn].face = face; e->in[e->nIn].nonce = interest.nonce; e->nIn++; }
      uint32_t exp = now + interest.lifetimeMs;
      if ((int32_t)(exp - e->expiryMs) > 0) e->expiryMs = exp;
      stats_.pitAggregated++;
      log("PIT_AGG", "I", &interest.name, face, interest.nonce, "");
      return;  // already pending upstream: do not forward again
    }
    // Same downstream, new nonce = retransmission: refresh and re-forward by flooding.
    e->in[idx].nonce = interest.nonce;
    e->expiryMs = now + interest.lifetimeMs;
    e->outNonce = interest.nonce;
    e->hasHopLimit = interest.hasHopLimit;
    e->hopLimit = interest.hopLimit;
    log("PIT_RETX", "I", &interest.name, face, interest.nonce, "");
    forwardInterest(*e, face, true);
    return;
  }
  e = pit_.insert(interest, now);
  if (!e) {
    stats_.dropPitFull++;
    log("DROP", "I", &interest.name, face, interest.nonce, "pit_full");
    return;
  }
  { uint16_t used = (uint16_t)pit_.used(); if (used > stats_.pitPeak) stats_.pitPeak = used; }
  e->in[0].face = face;
  e->in[0].nonce = interest.nonce;
  e->nIn = 1;
  e->outNonce = interest.nonce;
  e->hasHopLimit = interest.hasHopLimit;
  e->hopLimit = interest.hopLimit;

  // Local producer?
  for (size_t k = 0; k < nProducers_; k++) {
    if (prodPrefix_[k].isPrefixOf(interest.name)) {
      log("TO_PRODUCER", "I", &interest.name, face, interest.nonce, "");
      prodApp_[k]->onInterest(interest, *this);
      return;
    }
  }

  if (face != FACE_APP && interest.hasHopLimit && interest.hopLimit == 0) {
    stats_.dropHopLimit++;
    log("DROP", "I", &interest.name, face, interest.nonce, "hop_limit_exhausted");
    return;  // keep the PIT entry: it simply expires
  }
  forwardInterest(*e, face, false);
}

// Name under which a route is learned: the Data name without its last component
// (/mesh/A/temp/42 -> /mesh/A/temp), so one entry serves the whole stream.
Name Forwarder::routePrefix(const Name& dataName) {
  size_t n = dataName.componentCount();
  return dataName.prefix(n > 1 ? n - 1 : n);
}

void Forwarder::forwardInterest(PitEntry& e, uint8_t inFace, bool forceFlood) {
  uint32_t now = p_.nowMs();
  uint8_t dest = FACE_BROADCAST;
  const char* how = "flood";
  if (strategy_ == Strategy::SelfLearning && !forceFlood) {
    FibEntry* f = fib_.lpm(e.name, now);
    if (f && f->nexthop != inFace) {
      dest = f->nexthop;
      how = "unicast";
      // Retry timer like TCP's RTO: srtt + 4*rttvar, plus one rebroadcast delay of margin (at least UNICAST_RETRY_MIN_MS).
      uint32_t wait = f->srttMs + 4 * f->rttvarMs + delayMax_;
      e.retryAtMs = now + (wait < UNICAST_RETRY_MIN_MS ? UNICAST_RETRY_MIN_MS : wait);
    }
  }
  e.unicastTo = dest;
  e.retried = false;
  e.forwardedMs = now;

  Interest out;
  out.name = e.name;
  out.canBePrefix = e.canBePrefix;
  out.mustBeFresh = e.mustBeFresh;
  out.nonce = e.outNonce;
  int32_t remaining = (int32_t)(e.expiryMs - now);
  out.lifetimeMs = remaining > 0 ? (uint32_t)remaining : 1;
  out.hasHopLimit = e.hasHopLimit;
  out.hopLimit = e.hopLimit;
  uint8_t wire[MAX_PACKET];
  size_t n = out.encode(wire, sizeof(wire));
  if (!n) return;
  log("FWD", "I", &e.name, dest, e.outNonce, how);
  enqueue(dest, wire, n, inFace == FACE_APP && !forceFlood);
}

void Forwarder::processData(uint8_t face, const Data& data, const uint8_t* wire, size_t len) {
  uint32_t now = p_.nowMs();
  if (face != FACE_APP) {
    stats_.rxData++;
    log("RX", "D", &data.name, face, 0, "");
    if (!data.digestOk) {
      stats_.dropBadPacket++;
      log("DROP", "D", &data.name, face, 0, "bad_digest");
      return;
    }
  }
  // Find every PIT entry this Data satisfies.
  uint8_t downstream[PIT_MAX_IN * 2];
  size_t nDown = 0;
  bool anyMatch = false;
  bool toApp = false;
  for (PitEntry* e = pit_.begin(); e != pit_.end(); ++e) {
    if (!e->used) continue;
    bool match = e->canBePrefix ? e->name.isPrefixOf(data.name) : (e->name == data.name);
    if (!match) continue;
    anyMatch = true;
    if (face != FACE_APP && strategy_ == Strategy::SelfLearning) {
      // Self-learning: remember which neighbor brought the Data.
      uint32_t rtt = e->unicastTo == face || e->unicastTo == FACE_BROADCAST ? now - e->forwardedMs : 0;
      Name rp = routePrefix(data.name);
      FibEntry* before = fib_.lpm(rp, now);
      bool changed = !before || !(before->prefix == rp) || before->nexthop != face;
      fib_.update(rp, face, now, rtt ? rtt : 1);
      if (changed) {
        char info[24]; snprintf(info, sizeof(info), "rtt=%lu", (unsigned long)rtt);
        log("FIB_ADD", "", &rp, face, 0, info);
      }
    }
    for (uint8_t k = 0; k < e->nIn; k++) {
      uint8_t f = e->in[k].face;
      dnl_.add(e->name, e->in[k].nonce, now);
      if (f == FACE_APP) { toApp = true; continue; }
      if (f == face) continue;
      bool seen = false;
      for (size_t j = 0; j < nDown; j++) if (downstream[j] == f) seen = true;
      if (!seen && nDown < sizeof(downstream)) downstream[nDown++] = f;
    }
    dnl_.add(e->name, e->outNonce, now);
    // An Interest for this name may still sit in the tx queue (e.g. a retry); it is useless now.
    for (auto& t : txq_) {
      if (!t.used || packetType(t.pkt, t.len) != tlv::Interest) continue;
      Interest qi;
      if (qi.decode(t.pkt, t.len) && qi.name == e->name) { t.used = false; log("TX_CANCEL", "I", &qi.name, t.dest, qi.nonce, "satisfied"); }
    }
    pit_.erase(e);
  }
  if (!anyMatch) {
    // G5: unsolicited Data is dropped (and not cached).
    stats_.dropUnsolicited++;
    log("DROP", "D", &data.name, face, 0, "unsolicited");
    return;
  }
  if (csEnabled_) cs_.insert(data, wire, len, now);
  if (toApp && consumer_) consumer_->onData(data);
  if (nDown == 1) enqueue(downstream[0], wire, len, false);
  else if (nDown > 1) enqueue(FACE_BROADCAST, wire, len, false);
}

// ---------------- transmit path ----------------

uint32_t Forwarder::randomDelay() {
  if (delayMax_ <= delayMin_) return delayMin_;
  return delayMin_ + p_.random32() % (delayMax_ - delayMin_ + 1);
}

void Forwarder::enqueue(uint8_t dest, const uint8_t* pkt, size_t len, bool immediate) {
  if (len > MAX_PACKET) return;
  for (auto& t : txq_) {
    if (t.used) continue;
    t.used = true;
    t.dest = dest;
    t.len = len;
    memcpy(t.pkt, pkt, len);
    // G6: random delay before (re)broadcast to reduce collisions.
    t.dueMs = p_.nowMs() + (immediate ? 0 : randomDelay());
    { uint16_t used = (uint16_t)txQueueUsed(); if (used > stats_.txqPeak) stats_.txqPeak = used; }
    if (immediate) transmit(t);
    return;
  }
  stats_.dropTxQueueFull++;
  log("DROP", "", nullptr, dest, 0, "txq_full");
}

void Forwarder::transmit(TxItem& t) {
  t.used = false;
  if (failed_) return;
  uint8_t frame[MAX_FRAME];
  size_t n = LinkFrame::encode(self_, t.dest, t.pkt, t.len, frame, sizeof(frame));
  if (!n) return;
  uint32_t type = packetType(t.pkt, t.len);
  if (type == tlv::Interest) {
    Interest i; i.decode(t.pkt, t.len);
    stats_.txInterest++;
    char info[16]; snprintf(info, sizeof(info), "len=%u", (unsigned)n);
    log("TX", "I", &i.name, t.dest, i.nonce, info);
  } else {
    Data d; d.decode(t.pkt, t.len);
    stats_.txData++;
    char info[16]; snprintf(info, sizeof(info), "len=%u", (unsigned)n);
    log("TX", "D", &d.name, t.dest, 0, info);
  }
  p_.sendFrame(frame, n);
}

void Forwarder::poll() {
  uint32_t now = p_.nowMs();
  if (failed_) {
    for (auto& t : txq_) t.used = false;
    return;
  }
  // Due transmissions, oldest first.
  for (;;) {
    TxItem* best = nullptr;
    for (auto& t : txq_)
      if (t.used && timeReached(now, t.dueMs) && (!best || (int32_t)(t.dueMs - best->dueMs) < 0)) best = &t;
    if (!best) break;
    transmit(*best);
  }
  // PIT timers
  for (PitEntry* e = pit_.begin(); e != pit_.end(); ++e) {
    if (!e->used) continue;
    if (timeReached(now, e->expiryMs)) {
      stats_.pitExpired++;
      log("PIT_EXPIRE", "I", &e->name, e->unicastTo, e->outNonce, "");
      for (uint8_t k = 0; k < e->nIn; k++) dnl_.add(e->name, e->in[k].nonce, now);
      dnl_.add(e->name, e->outNonce, now);
      bool app = e->findIn(FACE_APP) >= 0;
      Name n = e->name;
      uint32_t nonce = e->outNonce;
      pit_.erase(e);
      if (app && consumer_) consumer_->onTimeout(n, nonce);
      continue;
    }
    // Self-learning failover: unicast got no answer in time -> forget route and flood.
    if (e->unicastTo != FACE_BROADCAST && !e->retried && timeReached(now, e->retryAtMs)) {
      stats_.unicastRetries++;
      FibEntry* f = fib_.lpm(e->name, now);
      if (f && f->nexthop == e->unicastTo && !f->isStatic) {
        log("FIB_DEL", "", &f->prefix, f->nexthop, 0, "no_reply");
        f->used = false;
      }
      // Fresh nonce: nodes that already saw the old one (and may hold the Data in
      // their CS) must not discard the retry as a duplicate.
      dnl_.add(e->name, e->outNonce, now);
      e->outNonce = p_.random32() | 1;
      log("RETRY", "I", &e->name, e->unicastTo, e->outNonce, "flood");
      forwardInterest(*e, FACE_APP, true);  // inFace irrelevant for flood
      e->retried = true;
    }
  }
  if (timeReached(now, nextStatMs_)) {
    nextStatMs_ = now + STAT_PERIOD_MS;
    logStats();
  }
}

}  // namespace ndn
