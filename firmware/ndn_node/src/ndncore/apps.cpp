#include "apps.h"
#include <stdio.h>
#include <string.h>

namespace ndn {

SensorProducer::SensorProducer(char nodeId, ReadTempFn readTemp) : node_(nodeId), readTemp_(readTemp) {
  char n[2] = {nodeId, 0};
  tempPrefix_.append("mesh"); tempPrefix_.append(n); tempPrefix_.append("temp");
  pingPrefix_.append("mesh"); pingPrefix_.append(n); pingPrefix_.append("ping");
}

void SensorProducer::attach(Forwarder& fw) {
  fw.registerProducer(tempPrefix_, this);
  fw.registerProducer(pingPrefix_, this);
}

void SensorProducer::onInterest(const Interest& interest, Forwarder& fw) {
  Data d;
  d.name = interest.name;
  d.freshnessMs = freshnessMs;
  char content[32];
  if (tempPrefix_.isPrefixOf(interest.name)) {
    float t = readTemp_ ? readTemp_() : 0.0f;
    snprintf(content, sizeof(content), "%.2f", (double)t);
  } else {
    strcpy(content, "pong");
  }
  d.content = (const uint8_t*)content;
  d.contentLen = strlen(content);
  fw.putData(d);
}

PeriodicConsumer::PeriodicConsumer(Forwarder& fw, Platform& p) : fw_(fw), p_(p) {}

void PeriodicConsumer::start(const char* prefixUri, uint32_t periodMs, uint32_t lifetimeMs) {
  prefix_.fromUri(prefixUri);
  periodMs_ = periodMs;
  lifetimeMs_ = lifetimeMs;
  nextMs_ = p_.nowMs();
  running_ = true;
  fw_.setConsumer(this);
}

void PeriodicConsumer::poll() {
  if (!running_ || !timeReached(p_.nowMs(), nextMs_)) return;
  nextMs_ += periodMs_;
  if (maxCount && sent_ >= maxCount) { running_ = false; return; }
  Interest i;
  i.name = prefix_;
  uint32_t seq = seqMod ? seq_ % seqMod : seq_;
  seq_++;
  i.name.appendNumber(seq);
  i.lifetimeMs = lifetimeMs_;
  i.hasHopLimit = true;
  i.hopLimit = hopLimit;
  // remember send time (slot reuse is fine: lifetime < MAX_PENDING * period in practice)
  Pending* slot = nullptr;
  for (auto& pd : pend_) if (!pd.used) { slot = &pd; break; }
  if (!slot) slot = &pend_[sent_ % MAX_PENDING];
  slot->used = true;
  slot->name = i.name;
  slot->sentUs = p_.nowUs();
  sent_++;
  fw_.expressInterest(i);
}

void PeriodicConsumer::onData(const Data& data) {
  for (auto& pd : pend_) {
    if (!pd.used || !(pd.name == data.name)) continue;
    pd.used = false;
    satisfied_++;
    uint64_t rttUs = p_.nowUs() - pd.sentUs;
    char content[24] = "";
    size_t n = data.contentLen < sizeof(content) - 1 ? data.contentLen : sizeof(content) - 1;
    for (size_t k = 0; k < n; k++) {
      char c = (char)data.content[k];
      content[k] = (c == ',' || c == '\n' || c == '\r') ? ' ' : c;
    }
    content[n] = 0;
    char info[64];
    snprintf(info, sizeof(info), "rtt_us=%lu;content=%s", (unsigned long)rttUs, content);
    fw_.log("SAT", "D", &data.name, FACE_APP, 0, info);
    return;
  }
}

void PeriodicConsumer::onTimeout(const Name& name, uint32_t nonce) {
  for (auto& pd : pend_) {
    if (!pd.used || !(pd.name == name)) continue;
    pd.used = false;
    timedOut_++;
    fw_.log("TIMEOUT", "I", &name, FACE_APP, nonce, "");
    return;
  }
}

}  // namespace ndn
