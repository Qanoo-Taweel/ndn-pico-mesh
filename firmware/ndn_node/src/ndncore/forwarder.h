// The NDN forwarder: receives frames, runs PIT/FIB/CS logic and the strategy.
#pragma once
#include "ndn_config.h"
#include "packet.h"
#include "tables.h"
#include "platform.h"

namespace ndn {

enum class Strategy : uint8_t { Flooding = 0, SelfLearning = 1 };

class Forwarder;

// Local producer app: gets Interests under its prefix and answers with Forwarder::putData().
class ProducerApp {
 public:
  virtual ~ProducerApp() {}
  virtual void onInterest(const Interest& interest, Forwarder& fw) = 0;
};

// Local consumer app: hears back about Interests it expressed.
class ConsumerApp {
 public:
  virtual ~ConsumerApp() {}
  virtual void onData(const Data& data) = 0;
  virtual void onTimeout(const Name& name, uint32_t nonce) = 0;
};

struct ForwarderStats {
  uint32_t rxInterest = 0, rxData = 0, txInterest = 0, txData = 0;
  uint32_t dropDuplicate = 0, dropHopLimit = 0, dropUnsolicited = 0, dropPitFull = 0;
  uint32_t dropBadPacket = 0, dropFiltered = 0, dropNotForMe = 0, dropTxQueueFull = 0;
  uint32_t csHit = 0, csMiss = 0, pitAggregated = 0, pitExpired = 0, unicastRetries = 0;
  uint16_t pitPeak = 0, txqPeak = 0;   // high-water marks (table occupancy)
};

class Forwarder {
 public:
  Forwarder(Platform& p, uint8_t selfId);

  // ---- configuration ----
  void setNeighbors(const uint8_t* ids, size_t n);  // neighbor filter (emulated radio range)
  bool isNeighbor(uint8_t id) const;
  void setStrategy(Strategy s) { strategy_ = s; }
  Strategy strategy() const { return strategy_; }
  void setCsEnabled(bool on) { csEnabled_ = on; if (!on) cs_.clear(); }
  bool csEnabled() const { return csEnabled_; }
  void setFailed(bool f) { failed_ = f; }  // "switch the node off" without unplugging it
  bool failed() const { return failed_; }
  void setTxDelay(uint32_t minMs, uint32_t maxMs) { delayMin_ = minMs; delayMax_ = maxMs; }
  void setVerbose(bool v) { verbose_ = v; }   // also log filtered / not-for-me frames
  void registerProducer(const Name& prefix, ProducerApp* app);
  void setConsumer(ConsumerApp* app) { consumer_ = app; }
  bool addStaticRoute(const Name& prefix, uint8_t nexthop);

  // ---- data path ----
  void onFrame(const uint8_t* frame, size_t len);       // from the UDP socket
  bool expressInterest(Interest& interest);             // from the local consumer app
  void putData(const Data& data);                       // from the local producer app
  void poll();                                          // call often: timers + tx queue

  // ---- info ----
  uint8_t id() const { return self_; }
  const ForwarderStats& stats() const { return stats_; }
  Pit& pit() { return pit_; }
  Fib& fib() { return fib_; }
  Cs& cs() { return cs_; }
  size_t txQueueUsed() const;
  void logStats();
  void log(const char* event, const char* pkt, const Name* name, int peer, uint32_t nonce, const char* info);

 private:
  struct TxItem {
    bool used = false;
    uint32_t dueMs = 0;
    uint8_t dest = 0;
    size_t len = 0;
    uint8_t pkt[MAX_PACKET];
  };

  void processInterest(uint8_t face, Interest& interest);
  void processData(uint8_t face, const Data& data, const uint8_t* wire, size_t len);
  void forwardInterest(PitEntry& e, uint8_t inFace, bool forceFlood);
  void enqueue(uint8_t dest, const uint8_t* pkt, size_t len, bool immediate);
  void transmit(TxItem& t);
  uint32_t randomDelay();
  static Name routePrefix(const Name& dataName);

  Platform& p_;
  uint8_t self_;
  uint8_t neighbors_[MAX_NEIGHBORS];
  size_t nNeighbors_ = 0;
  Strategy strategy_ = Strategy::SelfLearning;
  bool csEnabled_ = true;
  bool failed_ = false;
  bool verbose_ = false;
  uint32_t delayMin_ = TX_DELAY_MIN_MS, delayMax_ = TX_DELAY_MAX_MS;

  Pit pit_;
  Fib fib_;
  Cs cs_;
  DeadNonceList dnl_;
  TxItem txq_[TXQ_SIZE];

  static constexpr size_t MAX_PRODUCERS = 4;
  Name prodPrefix_[MAX_PRODUCERS];
  ProducerApp* prodApp_[MAX_PRODUCERS] = {};
  size_t nProducers_ = 0;
  ConsumerApp* consumer_ = nullptr;

  ForwarderStats stats_;
  uint32_t nextStatMs_ = 0;
};

}  // namespace ndn
