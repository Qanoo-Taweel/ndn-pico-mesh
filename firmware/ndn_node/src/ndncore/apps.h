// Example applications: a sensor producer and a periodic consumer.
#pragma once
#include "forwarder.h"

namespace ndn {

// Answers /mesh/<node>/temp/<seq> with a temperature reading and /mesh/<node>/ping/<seq> with "pong".
class SensorProducer : public ProducerApp {
 public:
  typedef float (*ReadTempFn)();
  SensorProducer(char nodeId, ReadTempFn readTemp);
  void attach(Forwarder& fw);       // registers /mesh/<node>/temp and /mesh/<node>/ping
  void onInterest(const Interest& interest, Forwarder& fw) override;
  uint32_t freshnessMs = 2000;
 private:
  char node_;
  ReadTempFn readTemp_;
  Name tempPrefix_, pingPrefix_;
};

// Sends one Interest every periodMs for prefix/<seq>, measures RTT and logs SAT / TIMEOUT.
class PeriodicConsumer : public ConsumerApp {
 public:
  PeriodicConsumer(Forwarder& fw, Platform& p);
  void start(const char* prefixUri, uint32_t periodMs, uint32_t lifetimeMs);
  void stop() { running_ = false; }
  // If > 0, names repeat: seq cycles 0..seqMod-1 (lets the Content Store help).
  uint32_t seqMod = 0;
  uint32_t maxCount = 0;           // 0 = run forever
  uint8_t hopLimit = DEFAULT_HOP_LIMIT;
  void poll();
  void onData(const Data& data) override;
  void onTimeout(const Name& name, uint32_t nonce) override;
  uint32_t sent() const { return sent_; }
  uint32_t satisfied() const { return satisfied_; }
  uint32_t timedOut() const { return timedOut_; }
  bool running() const { return running_; }
 private:
  struct Pending { bool used; Name name; uint64_t sentUs; };
  static constexpr size_t MAX_PENDING = 32;
  Pending pend_[MAX_PENDING] = {};
  Forwarder& fw_;
  Platform& p_;
  Name prefix_;
  uint32_t periodMs_ = 1000, lifetimeMs_ = DEFAULT_LIFETIME_MS;
  uint32_t nextMs_ = 0, seq_ = 0;
  uint32_t sent_ = 0, satisfied_ = 0, timedOut_ = 0;
  bool running_ = false;
};

}  // namespace ndn
