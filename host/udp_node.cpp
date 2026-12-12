// One NDN node as a normal PC process, talking real UDP multicast (224.0.23.170:56363).
// Run several of these on one computer (or on several computers in the same LAN) to get
// the same mesh as the Pico boards. Uses the same forwarder core as the firmware.
//
//   ndn_udp_node --id A --topology A-B,A-C,B-D,C-D,D-E --producer
//   ndn_udp_node --id E --consumer /mesh/A/temp --period 1000
//
// Type on stdin:  k = kill/revive (simulated failure)  f = flooding  l = learning
//                 c = toggle content store  s = print stats  q = quit
#include "ndncore.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <fcntl.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <random>
#include <string>

using namespace ndn;

class UdpPlatform : public Platform {
 public:
  int sock = -1;
  sockaddr_in dst{};
  std::mt19937 rng{std::random_device{}()};
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  uint64_t nowUs() override {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
  }
  uint32_t random32() override { return rng(); }
  void sendFrame(const uint8_t* f, size_t n) override {
    sendto(sock, f, n, 0, (sockaddr*)&dst, sizeof(dst));
  }
  void logLine(const char* line) override { printf("%s\n", line); fflush(stdout); }
};

static float hostTemp() {
  using namespace std::chrono;
  double s = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() / 1000.0;
  return 27.0f + 0.5f * (float)std::sin(s / 60.0);
}

int main(int argc, char** argv) {
  char id = 0;
  std::string topology = "A-B,A-C,B-D,C-D,D-E";
  bool producer = false;
  std::string consumerPrefix;
  uint32_t period = 1000, lifetime = 2000, seqmod = 0, count = 0;
  std::string strategy = "learn", iface = "127.0.0.1", bcast;
  bool cs = true;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--id") id = next()[0];
    else if (a == "--topology") topology = next();
    else if (a == "--producer") producer = true;
    else if (a == "--consumer") consumerPrefix = next();
    else if (a == "--period") period = atoi(next().c_str());
    else if (a == "--lifetime") lifetime = atoi(next().c_str());
    else if (a == "--seqmod") seqmod = atoi(next().c_str());
    else if (a == "--count") count = atoi(next().c_str());
    else if (a == "--strategy") strategy = next();
    else if (a == "--cs") cs = next() == "on";
    else if (a == "--iface") iface = next();          // local IP of the interface to use
    else if (a == "--broadcast") bcast = next();      // fallback, e.g. 192.168.1.255
    else { fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
  }
  if (!id) { fprintf(stderr, "need --id X\n"); return 2; }

  UdpPlatform p;
  p.sock = socket(AF_INET, SOCK_DGRAM, 0);
  int one = 1;
  setsockopt(p.sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
  setsockopt(p.sock, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_port = htons(UDP_PORT);
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(p.sock, (sockaddr*)&local, sizeof(local)) < 0) { perror("bind"); return 1; }
  p.dst.sin_family = AF_INET;
  p.dst.sin_port = htons(UDP_PORT);
  if (bcast.empty()) {
    char group[16];
    snprintf(group, sizeof(group), "%u.%u.%u.%u", MCAST_ADDR[0], MCAST_ADDR[1], MCAST_ADDR[2], MCAST_ADDR[3]);
    ip_mreq mreq{};
    inet_pton(AF_INET, group, &mreq.imr_multiaddr);
    inet_pton(AF_INET, iface.c_str(), &mreq.imr_interface);
    if (setsockopt(p.sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) { perror("IP_ADD_MEMBERSHIP"); return 1; }
    in_addr ifa{};
    inet_pton(AF_INET, iface.c_str(), &ifa);
    setsockopt(p.sock, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));
    unsigned char loop = 1, ttl = 1;
    setsockopt(p.sock, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    setsockopt(p.sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    inet_pton(AF_INET, group, &p.dst.sin_addr);
  } else {
    setsockopt(p.sock, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    inet_pton(AF_INET, bcast.c_str(), &p.dst.sin_addr);
  }
  fcntl(p.sock, F_SETFL, O_NONBLOCK);

  Forwarder fw(p, (uint8_t)id);
  uint8_t nb[MAX_NEIGHBORS];
  size_t nn = neighborsFromTopology(topology.c_str(), id, nb, MAX_NEIGHBORS);
  fw.setNeighbors(nb, nn);
  fw.setStrategy(strategy == "flood" ? Strategy::Flooding : Strategy::SelfLearning);
  fw.setCsEnabled(cs);
  printf("t_ms,node,event,pkt,name,peer,nonce,info\n");
  std::string nbs;
  for (size_t j = 0; j < nn; j++) nbs += (char)nb[j];
  fw.log("BOOT", "", nullptr, -1, 0, ("neighbors=" + nbs + ";strategy=" + strategy).c_str());

  SensorProducer prod(id, hostTemp);
  if (producer) prod.attach(fw);
  PeriodicConsumer cons(fw, p);
  cons.seqMod = seqmod;
  cons.maxCount = count;
  if (!consumerPrefix.empty()) cons.start(consumerPrefix.c_str(), period, lifetime);

  uint8_t buf[2048];
  for (;;) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(p.sock, &rf);
    FD_SET(0, &rf);
    timeval tv{0, 1000};
    select(p.sock + 1, &rf, nullptr, nullptr, &tv);
    if (FD_ISSET(p.sock, &rf)) {
      ssize_t n;
      while ((n = recv(p.sock, buf, sizeof(buf), 0)) > 0) fw.onFrame(buf, (size_t)n);
    }
    if (FD_ISSET(0, &rf)) {
      char c;
      if (read(0, &c, 1) <= 0) { FD_CLR(0, &rf); }
      else switch (c) {
        case 'k': fw.setFailed(!fw.failed()); fw.log(fw.failed() ? "NODE_DOWN" : "NODE_UP", "", nullptr, -1, 0, "manual"); break;
        case 'f': fw.setStrategy(Strategy::Flooding); fw.log("CONFIG", "", nullptr, -1, 0, "strategy=flood"); break;
        case 'l': fw.setStrategy(Strategy::SelfLearning); fw.log("CONFIG", "", nullptr, -1, 0, "strategy=learn"); break;
        case 'c': fw.setCsEnabled(!fw.csEnabled()); fw.log("CONFIG", "", nullptr, -1, 0, fw.csEnabled() ? "cs=1" : "cs=0"); break;
        case 's': fw.logStats(); break;
        case 'q': return 0;
      }
    }
    if (!fw.failed()) cons.poll();
    fw.poll();
  }
}
