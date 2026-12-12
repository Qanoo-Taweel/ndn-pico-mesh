// Unit tests for the forwarder core (no framework needed).
#include "ndncore.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>

using namespace ndn;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// Fake platform that records what the forwarder sends and logs.
struct FakePlatform : Platform {
  uint64_t t = 0;
  uint32_t r = 12345;
  std::vector<std::vector<uint8_t>> sent;
  std::vector<std::string> logs;
  uint64_t nowUs() override { return t; }
  uint32_t random32() override { r = r * 1103515245 + 12345; return r; }
  void sendFrame(const uint8_t* f, size_t n) override { sent.emplace_back(f, f + n); }
  void logLine(const char* l) override { logs.emplace_back(l); }
  bool logged(const char* needle) const {
    for (auto& s : logs) if (s.find(needle) != std::string::npos) return true;
    return false;
  }
  void advance(Forwarder& fw, uint32_t ms) { for (uint32_t i = 0; i < ms; i++) { t += 1000; fw.poll(); } }
};

static std::vector<uint8_t> frame(uint8_t sender, uint8_t dest, const uint8_t* pkt, size_t n) {
  uint8_t f[MAX_FRAME];
  size_t len = LinkFrame::encode(sender, dest, pkt, n, f, sizeof(f));
  return std::vector<uint8_t>(f, f + len);
}

static std::vector<uint8_t> interestFrame(uint8_t sender, const char* uri, uint32_t nonce, uint8_t hop = 5) {
  Interest i; i.name.fromUri(uri); i.nonce = nonce; i.hasHopLimit = true; i.hopLimit = hop;
  uint8_t w[MAX_PACKET]; size_t n = i.encode(w, sizeof(w));
  return frame(sender, 0, w, n);
}

static std::vector<uint8_t> dataFrame(uint8_t sender, const char* uri, const char* content = "x") {
  Data d; d.name.fromUri(uri); d.content = (const uint8_t*)content; d.contentLen = strlen(content);
  uint8_t w[MAX_PACKET]; size_t n = d.encode(w, sizeof(w));
  return frame(sender, 0, w, n);
}

// Destination of the most recent Interest frame sent (-1 if none).
static int lastInterestDest(const FakePlatform& p) {
  for (auto it = p.sent.rbegin(); it != p.sent.rend(); ++it) {
    LinkFrame lf; lf.decode(it->data(), it->size());
    if (packetType(lf.packet, lf.packetLen) == tlv::Interest) return lf.dest;
  }
  return -1;
}

static void testTlvAndName() {
  Name n; CHECK(n.fromUri("/mesh/A/temp/42"));
  CHECK(n.componentCount() == 4);
  char buf[64]; n.toUri(buf, sizeof(buf));
  CHECK(strcmp(buf, "/mesh/A/temp/42") == 0);
  Name p; p.fromUri("/mesh/A");
  CHECK(p.isPrefixOf(n));
  Name q; q.fromUri("/mesh/AB");
  CHECK(!q.isPrefixOf(n));
  CHECK(n.prefix(3).componentCount() == 3);
  // Exact bytes of a GenericNameComponent: 08 04 'm' 'e' 's' 'h'
  CHECK(n.value()[0] == 0x08 && n.value()[1] == 4 && n.value()[2] == 'm');
}

static void testInterestEncoding() {
  Interest i; i.name.fromUri("/mesh/A/ping/1"); i.nonce = 0x01020304; i.lifetimeMs = 2000;
  i.mustBeFresh = true; i.hasHopLimit = true; i.hopLimit = 3;
  uint8_t w[MAX_PACKET]; size_t n = i.encode(w, sizeof(w));
  CHECK(n > 0 && w[0] == 0x05);
  Interest j; CHECK(j.decode(w, n));
  CHECK(j.name == i.name && j.nonce == 0x01020304 && j.lifetimeMs == 2000);
  CHECK(j.mustBeFresh && !j.canBePrefix && j.hasHopLimit && j.hopLimit == 3);
  // Known-good wire bytes for a minimal Interest /a with nonce 0xAABBCCDD and default lifetime.
  Interest k; k.name.fromUri("/a"); k.nonce = 0xAABBCCDD; k.lifetimeMs = 4000;
  n = k.encode(w, sizeof(w));
  const uint8_t expect[] = {0x05, 0x0B, 0x07, 0x03, 0x08, 0x01, 'a', 0x0A, 0x04, 0xAA, 0xBB, 0xCC, 0xDD};
  CHECK(n == sizeof(expect) && memcmp(w, expect, n) == 0);
  // Truncated packet must be rejected.
  CHECK(!j.decode(w, n - 1));
}

static void testDataEncoding() {
  Data d; d.name.fromUri("/mesh/A/temp/7"); d.freshnessMs = 1000;
  const char* c = "26.50"; d.content = (const uint8_t*)c; d.contentLen = 5;
  uint8_t w[MAX_PACKET]; size_t n = d.encode(w, sizeof(w));
  CHECK(n > 0 && w[0] == 0x06);
  Data e; CHECK(e.decode(w, n));
  CHECK(e.name == d.name && e.contentLen == 5 && memcmp(e.content, "26.50", 5) == 0);
  CHECK(e.freshnessMs == 1000 && e.digestOk);
  w[n - 1] ^= 0xFF;   // corrupt signature
  CHECK(e.decode(w, n) && !e.digestOk);
}

static void testSha256() {
  uint8_t out[32];
  Sha256::hash((const uint8_t*)"abc", 3, out);
  const uint8_t expect[4] = {0xba, 0x78, 0x16, 0xbf};
  CHECK(memcmp(out, expect, 4) == 0);
}

static void testLinkFrame() {
  uint8_t pkt[] = {0x05, 0x00};
  auto f = frame('B', 'D', pkt, 2);
  LinkFrame lf; CHECK(lf.decode(f.data(), f.size()));
  CHECK(lf.sender == 'B' && lf.dest == 'D' && lf.packetLen == 2);
}

static void testTopology() {
  uint8_t nb[8];
  size_t n = neighborsFromTopology("A-B,A-C,B-D,C-D,D-E", 'D', nb, 8);
  CHECK(n == 3 && nb[0] == 'B' && nb[1] == 'C' && nb[2] == 'E');
}

// Node D (neighbors B, C, E) forwarding tests.
static void testForwarding() {
  FakePlatform p; Forwarder fw(p, 'D');
  uint8_t nb[] = {'B', 'C', 'E'}; fw.setNeighbors(nb, 3);
  fw.setTxDelay(5, 50);

  // Neighbor filter: A is not D's neighbor.
  auto fa = interestFrame('A', "/mesh/A/temp/1", 111);
  fw.onFrame(fa.data(), fa.size());
  CHECK(fw.stats().dropFiltered == 1 && fw.pit().used() == 0);

  // Interest from E -> PIT entry, flooded after a random delay (not immediately).
  auto fi = interestFrame('E', "/mesh/A/temp/1", 222, 5);
  fw.onFrame(fi.data(), fi.size());
  CHECK(fw.pit().used() == 1);
  CHECK(p.sent.empty());
  p.advance(fw, 51);
  CHECK(p.sent.size() == 1);
  LinkFrame lf; lf.decode(p.sent[0].data(), p.sent[0].size());
  Interest out; out.decode(lf.packet, lf.packetLen);
  CHECK(lf.dest == FACE_BROADCAST && out.nonce == 222 && out.hopLimit == 4);

  // Same name+nonce heard again (e.g. B re-floods it) -> duplicate dropped.
  auto dup = interestFrame('B', "/mesh/A/temp/1", 222, 3);
  fw.onFrame(dup.data(), dup.size());
  CHECK(fw.stats().dropDuplicate == 1);

  // HopLimit 0 is never forwarded.
  auto h0 = interestFrame('E', "/mesh/A/temp/9", 333, 0);
  fw.onFrame(h0.data(), h0.size());
  CHECK(fw.stats().dropHopLimit == 1);

  // Unsolicited Data dropped.
  auto ud = dataFrame('B', "/mesh/A/temp/77");
  fw.onFrame(ud.data(), ud.size());
  CHECK(fw.stats().dropUnsolicited == 1 && fw.cs().used() == 0);

  // Data from B satisfies the PIT, goes back to E (addressed), is cached, and B is learned.
  size_t before = p.sent.size();
  auto d1 = dataFrame('B', "/mesh/A/temp/1", "25.0");
  fw.onFrame(d1.data(), d1.size());
  CHECK(fw.pit().used() == 0 && fw.cs().used() == 1);
  p.advance(fw, 51);
  CHECK(p.sent.size() == before + 1);
  lf.decode(p.sent.back().data(), p.sent.back().size());
  CHECK(lf.dest == 'E' && packetType(lf.packet, lf.packetLen) == tlv::Data);
  Name route; route.fromUri("/mesh/A/temp");
  FibEntry* fe = fw.fib().lpm(route, p.nowMs());
  CHECK(fe && fe->nexthop == 'B');

  // Second copy of the same Data (from C) -> unsolicited now.
  auto d1c = dataFrame('C', "/mesh/A/temp/1", "25.0");
  fw.onFrame(d1c.data(), d1c.size());
  CHECK(fw.stats().dropUnsolicited == 2);

  // Same name again, new nonce -> answered from CS.
  auto again = interestFrame('E', "/mesh/A/temp/1", 444);
  fw.onFrame(again.data(), again.size());
  CHECK(fw.stats().csHit == 1 && fw.pit().used() == 0);

  // Self-learning: next Interest is unicast to B.
  auto i2 = interestFrame('E', "/mesh/A/temp/2", 555);
  fw.onFrame(i2.data(), i2.size());
  p.advance(fw, 60);
  CHECK(lastInterestDest(p) == 'B');
  // B is dead: no Data -> after retry timeout, route is dropped and the Interest flooded.
  p.advance(fw, 400);
  CHECK(fw.stats().unicastRetries == 1);
  CHECK(lastInterestDest(p) == FACE_BROADCAST);
  CHECK(p.logged("FIB_DEL"));
  // C answers -> route switches to C.
  auto d2 = dataFrame('C', "/mesh/A/temp/2");
  fw.onFrame(d2.data(), d2.size());
  fe = fw.fib().lpm(route, p.nowMs());
  CHECK(fe && fe->nexthop == 'C');

  // PIT aggregation: same name from two downstreams -> forwarded once.
  FakePlatform p2; Forwarder fw2(p2, 'D'); fw2.setNeighbors(nb, 3); fw2.setStrategy(Strategy::Flooding);
  auto x1 = interestFrame('E', "/mesh/A/temp/5", 1);
  auto x2 = interestFrame('C', "/mesh/A/temp/5", 2);
  fw2.onFrame(x1.data(), x1.size());
  fw2.onFrame(x2.data(), x2.size());
  p2.advance(fw2, 60);
  CHECK(p2.sent.size() == 1 && fw2.stats().pitAggregated == 1);
  // Data from B goes to both -> one broadcast.
  auto xd = dataFrame('B', "/mesh/A/temp/5");
  fw2.onFrame(xd.data(), xd.size());
  p2.advance(fw2, 60);
  lf.decode(p2.sent.back().data(), p2.sent.back().size());
  CHECK(p2.sent.size() == 2 && lf.dest == FACE_BROADCAST);

  // PIT expiry.
  auto x3 = interestFrame('E', "/mesh/A/temp/6", 3);
  fw2.onFrame(x3.data(), x3.size());
  p2.advance(fw2, 2100);
  CHECK(fw2.pit().used() == 0 && fw2.stats().pitExpired == 1);
}

static void testTablesBounded() {
  FakePlatform p; Forwarder fw(p, 'D');
  uint8_t nb[] = {'E'}; fw.setNeighbors(nb, 1);
  for (uint32_t k = 0; k < PIT_SIZE + 5; k++) {
    char uri[32]; snprintf(uri, sizeof(uri), "/x/%u", k);
    auto f = interestFrame('E', uri, 1000 + k);
    fw.onFrame(f.data(), f.size());
    p.advance(fw, 1);
  }
  CHECK(fw.pit().used() == PIT_SIZE && fw.stats().dropPitFull == 5);
}

// Producer + consumer through one forwarder each, linked directly.
static void testEndToEnd() {
  FakePlatform pa, pb;
  Forwarder a(pa, 'A'), b(pb, 'B');
  uint8_t na[] = {'B'}, nbb[] = {'A'};
  a.setNeighbors(na, 1); b.setNeighbors(nbb, 1);
  SensorProducer prod('A', []() { return 21.5f; });
  prod.attach(a);
  PeriodicConsumer cons(b, pb);
  cons.maxCount = 3;
  cons.start("/mesh/A/temp", 100, 1000);
  for (int ms = 0; ms < 600; ms++) {
    pa.t += 1000; pb.t += 1000;
    cons.poll();
    a.poll(); b.poll();
    for (auto& f : pa.sent) b.onFrame(f.data(), f.size());
    for (auto& f : pb.sent) a.onFrame(f.data(), f.size());
    pa.sent.clear(); pb.sent.clear();
  }
  CHECK(cons.sent() == 3 && cons.satisfied() == 3);
  CHECK(pb.logged("SAT,D,/mesh/A/temp/0"));
  CHECK(pb.logged("content=21.50"));
}

int main() {
  testTlvAndName();
  testInterestEncoding();
  testDataEncoding();
  testSha256();
  testLinkFrame();
  testTopology();
  testForwarding();
  testTablesBounded();
  testEndToEnd();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
