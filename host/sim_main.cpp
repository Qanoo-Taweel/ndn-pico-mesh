// In-process discrete-time simulator of the 5-node Pico mesh.
// Every node runs the real forwarder core. The "air" is one shared multicast channel
// (everyone hears everyone, like the shared Wi-Fi network); the neighbor filter inside
// the core turns it into the multi-hop topology, exactly as on the boards.
//
// Link model (assumption, NOT measured on hardware): each frame reaches each other node
// after base + jitter delay, and is lost with probability --loss.
#include "ndncore.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <map>
#include <queue>
#include <random>
#include <string>
#include <vector>
#include <memory>

using namespace ndn;

struct Options {
  std::string topology = "A-B,A-C,B-D,C-D,D-E";
  char producer = 'A';
  std::string consumers = "E";
  std::string strategy = "learn";
  bool cs = true;
  double durationS = 120;
  uint32_t periodMs = 1000;
  uint32_t lifetimeMs = 2000;
  uint32_t seqMod = 0;
  uint32_t count = 0;
  double loss = 0.01;
  double baseDelayMs = 1.5;
  double jitterMs = 1.0;
  uint32_t delayMin = TX_DELAY_MIN_MS, delayMax = TX_DELAY_MAX_MS;
  uint32_t seed = 1;
  std::vector<std::pair<char, double>> kills, revives;
  char killNexthopOf = 0;      // kill the node that this node currently uses as next hop
  double killNexthopAt = -1;
  std::string out = "-";
  double consumerStartS = 2.0;
  double staggerS = 0;          // consumer k starts k*stagger seconds after the first
};

static uint64_t g_nowUs = 0;
static FILE* g_log = stdout;

struct Frame { uint64_t atUs; int dst; std::vector<uint8_t> bytes; uint64_t seq; };
struct FrameCmp { bool operator()(const Frame& a, const Frame& b) const {
  return a.atUs != b.atUs ? a.atUs > b.atUs : a.seq > b.seq; } };

class Medium;

class SimNode : public Platform {
 public:
  SimNode(char id, uint32_t seed, Medium& m) : id_(id), rng_(seed), medium_(m), fw(*this, (uint8_t)id) {}
  uint64_t nowUs() override { return g_nowUs; }
  uint32_t random32() override { return rng_(); }
  void sendFrame(const uint8_t* f, size_t n) override;
  void logLine(const char* line) override { fprintf(g_log, "%s\n", line); }
  int32_t freeHeap() override { return -1; }
  char id_;
  std::mt19937 rng_;
  Medium& medium_;
  Forwarder fw;
  std::unique_ptr<SensorProducer> producer;
  std::unique_ptr<PeriodicConsumer> consumer;
  bool alive = true;
};

class Medium {
 public:
  Medium(const Options& o) : o_(o), rng_(o.seed * 7919 + 1) {}
  std::vector<SimNode*> nodes;
  std::priority_queue<Frame, std::vector<Frame>, FrameCmp> q;
  uint64_t seq = 0;
  uint64_t framesOnAir = 0;
  void send(SimNode* from, const uint8_t* f, size_t n) {
    framesOnAir++;
    std::uniform_real_distribution<double> u(0, 1);
    std::exponential_distribution<double> ex(1.0 / std::max(o_.jitterMs, 1e-6));
    for (size_t i = 0; i < nodes.size(); i++) {
      if (nodes[i] == from) continue;
      if (u(rng_) < o_.loss) continue;
      double d = o_.baseDelayMs + (o_.jitterMs > 0 ? ex(rng_) : 0);
      q.push(Frame{g_nowUs + (uint64_t)(d * 1000), (int)i, std::vector<uint8_t>(f, f + n), seq++});
    }
  }
 private:
  const Options& o_;
  std::mt19937 rng_;
};

void SimNode::sendFrame(const uint8_t* f, size_t n) { if (alive) medium_.send(this, f, n); }

static float fakeTemp() {
  // Smooth fake reading around 27 C (the simulator has no sensor).
  return 27.0f + 0.5f * (float)std::sin((double)g_nowUs / 6e7);
}

static void usage() {
  fprintf(stderr,
    "ndn_sim [options]\n"
    "  --topology A-B,A-C,B-D,C-D,D-E   links (neighbor filter)\n"
    "  --producer A                     node that publishes /mesh/<id>/temp\n"
    "  --consumers E[,D,...]            nodes that request /mesh/<producer>/temp/<seq>\n"
    "  --strategy learn|flood           forwarding strategy\n"
    "  --cs on|off                      content store\n"
    "  --duration 120                   seconds of simulated time\n"
    "  --period 1000 --lifetime 2000    consumer interval / Interest lifetime (ms)\n"
    "  --seqmod N                       names repeat every N (for cache tests)\n"
    "  --stagger S                      start the k-th consumer k*S seconds later\n"
    "  --count N                        stop each consumer after N Interests\n"
    "  --kill B@60 --revive B@90        switch a node off/on at time (s); repeatable\n"
    "  --kill-nexthop-of D@60           switch off whichever node D currently routes through\n"
    "  --sizes                          print table memory sizes and exit\n"
    "  --loss 0.01 --base-delay 1.5 --jitter 1.0   link model\n"
    "  --tx-delay 5,50                  random rebroadcast delay window (ms)\n"
    "  --seed 1 --out log.csv\n");
}

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { if (i + 1 >= argc) { usage(); exit(2); } return argv[++i]; };
    if (a == "--topology") o.topology = next();
    else if (a == "--producer") o.producer = next()[0];
    else if (a == "--consumers") o.consumers = next();
    else if (a == "--strategy") o.strategy = next();
    else if (a == "--cs") o.cs = next() == "on";
    else if (a == "--duration") o.durationS = atof(next().c_str());
    else if (a == "--period") o.periodMs = atoi(next().c_str());
    else if (a == "--lifetime") o.lifetimeMs = atoi(next().c_str());
    else if (a == "--seqmod") o.seqMod = atoi(next().c_str());
    else if (a == "--count") o.count = atoi(next().c_str());
    else if (a == "--loss") o.loss = atof(next().c_str());
    else if (a == "--base-delay") o.baseDelayMs = atof(next().c_str());
    else if (a == "--jitter") o.jitterMs = atof(next().c_str());
    else if (a == "--tx-delay") { std::string v = next(); sscanf(v.c_str(), "%u,%u", &o.delayMin, &o.delayMax); }
    else if (a == "--seed") o.seed = atoi(next().c_str());
    else if (a == "--out") o.out = next();
    else if (a == "--start") o.consumerStartS = atof(next().c_str());
    else if (a == "--stagger") o.staggerS = atof(next().c_str());
    else if (a == "--sizes") {
      printf("PIT %zu entries: %zu bytes\nFIB %zu entries: %zu bytes\nCS %zu entries: %zu bytes\n"
             "DNL %zu entries\nForwarder object total: %zu bytes\n",
             PIT_SIZE, sizeof(Pit), FIB_SIZE, sizeof(Fib), CS_SIZE, sizeof(Cs), DNL_SIZE, sizeof(Forwarder));
      return 0;
    }
    else if (a == "--kill-nexthop-of") {
      std::string v = next();
      auto at = v.find('@');
      if (at == std::string::npos) { usage(); return 2; }
      o.killNexthopOf = v[0]; o.killNexthopAt = atof(v.c_str() + at + 1);
    }
    else if (a == "--kill" || a == "--revive") {
      std::string v = next();
      auto at = v.find('@');
      if (at == std::string::npos) { usage(); return 2; }
      (a == "--kill" ? o.kills : o.revives).push_back({v[0], atof(v.c_str() + at + 1)});
    } else { usage(); return a == "--help" ? 0 : 2; }
  }
  if (o.out != "-") {
    g_log = fopen(o.out.c_str(), "w");
    if (!g_log) { perror("open log"); return 1; }
  }
  fprintf(g_log, "t_ms,node,event,pkt,name,peer,nonce,info\n");

  // Collect node ids from the topology string.
  std::string ids;
  for (char c : o.topology) if (c >= 'A' && c <= 'Z' && ids.find(c) == std::string::npos) ids += c;

  Medium medium(o);
  std::vector<std::unique_ptr<SimNode>> nodes;
  for (size_t k = 0; k < ids.size(); k++) {
    nodes.emplace_back(new SimNode(ids[k], o.seed * 1000 + (uint32_t)k, medium));
    SimNode& n = *nodes.back();
    medium.nodes.push_back(&n);
    uint8_t nb[MAX_NEIGHBORS];
    size_t nn = neighborsFromTopology(o.topology.c_str(), n.id_, nb, MAX_NEIGHBORS);
    n.fw.setNeighbors(nb, nn);
    n.fw.setStrategy(o.strategy == "flood" ? Strategy::Flooding : Strategy::SelfLearning);
    n.fw.setCsEnabled(o.cs);
    n.fw.setTxDelay(o.delayMin, o.delayMax);
    char info[96];
    std::string nbs;
    for (size_t j = 0; j < nn; j++) nbs += (char)nb[j];
    snprintf(info, sizeof(info), "neighbors=%s;strategy=%s;cs=%d;sim_seed=%u", nbs.c_str(), o.strategy.c_str(), o.cs, o.seed);
    n.fw.log("BOOT", "", nullptr, -1, 0, info);
    if (n.id_ == o.producer) {
      n.producer.reset(new SensorProducer(n.id_, fakeTemp));
      n.producer->attach(n.fw);
    }
  }
  char prefix[32];
  snprintf(prefix, sizeof(prefix), "/mesh/%c/temp", o.producer);

  uint64_t endUs = (uint64_t)(o.durationS * 1e6);
  uint64_t startUs = (uint64_t)(o.consumerStartS * 1e6);
  bool started = false;
  const uint64_t tick = 250;  // 0.25 ms resolution
  for (g_nowUs = 0; g_nowUs <= endUs; g_nowUs += tick) {
    if (!started && g_nowUs >= startUs) {
      bool all = true;
      for (auto& n : nodes) {
        size_t k = o.consumers.find(n->id_);
        if (k == std::string::npos || n->consumer) continue;
        if (g_nowUs < startUs + (uint64_t)(k * o.staggerS * 1e6)) { all = false; continue; }
        n->consumer.reset(new PeriodicConsumer(n->fw, *n));
        n->consumer->seqMod = o.seqMod;
        n->consumer->maxCount = o.count;
        n->consumer->start(prefix, o.periodMs, o.lifetimeMs);
      }
      started = all;
    }
    for (auto& k : o.kills)
      if (k.second >= 0 && g_nowUs >= (uint64_t)(k.second * 1e6))
        for (auto& n : nodes) if (n->id_ == k.first) {
          n->alive = false; n->fw.setFailed(true); n->fw.log("NODE_DOWN", "", nullptr, -1, 0, "sim_kill"); k.second = -1; }
    if (o.killNexthopAt >= 0 && g_nowUs >= (uint64_t)(o.killNexthopAt * 1e6)) {
      o.killNexthopAt = -1;
      for (auto& n : nodes) if (n->id_ == o.killNexthopOf) {
        Name route; route.fromUri(prefix);
        FibEntry* f = n->fw.fib().lpm(route, n->nowMs());
        if (f) o.kills.push_back({(char)f->nexthop, g_nowUs / 1e6});
      }
    }
    for (auto& k : o.revives)
      if (k.second >= 0 && g_nowUs >= (uint64_t)(k.second * 1e6))
        for (auto& n : nodes) if (n->id_ == k.first) {
          n->alive = true; n->fw.setFailed(false); n->fw.log("NODE_UP", "", nullptr, -1, 0, "sim_revive"); k.second = -1; }
    while (!medium.q.empty() && medium.q.top().atUs <= g_nowUs) {
      Frame f = medium.q.top();
      medium.q.pop();
      SimNode* dst = medium.nodes[f.dst];
      if (dst->alive) dst->fw.onFrame(f.bytes.data(), f.bytes.size());
    }
    for (auto& n : nodes) {
      if (!n->alive) continue;
      if (n->consumer) n->consumer->poll();
      n->fw.poll();
    }
  }
  for (auto& n : nodes) {
    n->fw.logStats();
    if (n->consumer)
      fprintf(stderr, "consumer %c: sent=%u satisfied=%u timeout=%u\n", n->id_,
              n->consumer->sent(), n->consumer->satisfied(), n->consumer->timedOut());
  }
  fprintf(stderr, "frames on air: %llu\n", (unsigned long long)medium.framesOnAir);
  if (g_log != stdout) fclose(g_log);
  return 0;
}
