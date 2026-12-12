// NDN mesh node for Raspberry Pi Pico 2 W (Arduino-Pico core by Earle Philhower).
// Board: "Raspberry Pi Pico 2W". All forwarding logic lives in src/ndncore (portable C++),
// the same code that the PC simulator runs.
//
// Serial commands (115200 baud, type a letter + Enter):
//   s = print stats    k = kill/revive this node (failure test)    f = flooding   l = learning
//   c = toggle Content Store   p = start/stop consumer   m = toggle repeating names (CS test)
//   h = help
#include <WiFi.h>
#include <WiFiUdp.h>
#include "config.h"
#include "src/ndncore/ndncore.h"

using namespace ndn;

static WiFiUDP udp;
static IPAddress g_dst;

class PicoPlatform : public Platform {
 public:
  uint64_t nowUs() override { return time_us_64(); }
  uint32_t random32() override { return rp2040.hwrand32(); }
  void sendFrame(const uint8_t* f, size_t n) override {
    if (WiFi.status() != WL_CONNECTED) return;
#if USE_BROADCAST
    udp.beginPacket(g_dst, UDP_PORT);
#else
    udp.beginPacketMulticast(g_dst, UDP_PORT, WiFi.localIP(), 1);
#endif
    udp.write(f, n);
    udp.endPacket();
  }
  void logLine(const char* line) override { Serial.println(line); }
  int32_t freeHeap() override { return rp2040.getFreeHeap(); }
};

static PicoPlatform platform;
static Forwarder fw(platform, (uint8_t)NODE_ID);
static float readTemp() { return analogReadTemp(); }
static SensorProducer producer(NODE_ID, readTemp);
static PeriodicConsumer consumer(fw, platform);
static bool isConsumer = false;
static uint8_t frameBuf[1500];

static void connectWifi() {
  WiFi.mode(WIFI_STA);
  char host[16];
  snprintf(host, sizeof(host), "ndn-node-%c", NODE_ID);
  WiFi.setHostname(host);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
    if (millis() - t0 > 20000) { Serial.println("# wifi: still trying..."); t0 = millis(); }
  }
  digitalWrite(LED_BUILTIN, HIGH);
#if USE_BROADCAST
  IPAddress ip = WiFi.localIP(), mask = WiFi.subnetMask();
  g_dst = IPAddress(ip[0] | ~mask[0], ip[1] | ~mask[1], ip[2] | ~mask[2], ip[3] | ~mask[3]);
  udp.begin(UDP_PORT);
#else
  g_dst = IPAddress(MCAST_ADDR[0], MCAST_ADDR[1], MCAST_ADDR[2], MCAST_ADDR[3]);
  udp.beginMulticast(g_dst, UDP_PORT);
#endif
  Serial.print("# wifi connected, ip=");
  Serial.print(WiFi.localIP());
  Serial.print(" sending to ");
  Serial.println(g_dst);
}

static void help() {
  Serial.println("# commands: s=stats k=kill/revive f=flood l=learn c=CS on/off p=consumer on/off m=repeat names h=help");
}

static void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    switch (c) {
      case 's': fw.logStats(); break;
      case 'k':
        fw.setFailed(!fw.failed());
        fw.log(fw.failed() ? "NODE_DOWN" : "NODE_UP", "", nullptr, -1, 0, "manual");
        break;
      case 'f': fw.setStrategy(Strategy::Flooding); fw.log("CONFIG", "", nullptr, -1, 0, "strategy=flood"); break;
      case 'l': fw.setStrategy(Strategy::SelfLearning); fw.log("CONFIG", "", nullptr, -1, 0, "strategy=learn"); break;
      case 'c':
        fw.setCsEnabled(!fw.csEnabled());
        fw.log("CONFIG", "", nullptr, -1, 0, fw.csEnabled() ? "cs=1" : "cs=0");
        break;
      case 'p': {
        if (consumer.running()) { consumer.stop(); fw.log("CONFIG", "", nullptr, -1, 0, "consumer=0"); }
        else {
          char prefix[24];
          snprintf(prefix, sizeof(prefix), "/mesh/%c/temp", PRODUCER_ID);
          consumer.start(prefix, CONSUMER_PERIOD_MS, INTEREST_LIFETIME_MS);
          fw.log("CONFIG", "", nullptr, -1, 0, "consumer=1");
        }
        break;
      }
      case 'm':
        consumer.seqMod = consumer.seqMod ? 0 : 10;
        fw.log("CONFIG", "", nullptr, -1, 0, consumer.seqMod ? "seqmod=10" : "seqmod=0");
        break;
      case 'h': help(); break;
      default: break;
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 3000) delay(10);  // wait a bit for the USB serial monitor
  Serial.println("t_ms,node,event,pkt,name,peer,nonce,info");
  connectWifi();

  uint8_t nb[MAX_NEIGHBORS];
  size_t nn = neighborsFromTopology(TOPOLOGY, NODE_ID, nb, MAX_NEIGHBORS);
  fw.setNeighbors(nb, nn);
  fw.setStrategy(START_WITH_LEARNING ? Strategy::SelfLearning : Strategy::Flooding);
  fw.setCsEnabled(START_WITH_CS);
  fw.setVerbose(VERBOSE_FILTER_LOG);

  char info[96], nbs[MAX_NEIGHBORS + 1] = "";
  for (size_t i = 0; i < nn; i++) nbs[i] = (char)nb[i];
  nbs[nn] = 0;
  snprintf(info, sizeof(info), "neighbors=%s;heap=%d;chip=%s", nbs, rp2040.getFreeHeap(), rp2040.getChipID());
  fw.log("BOOT", "", nullptr, -1, 0, info);

  if (NODE_ID == PRODUCER_ID) producer.attach(fw);
  for (const char* p = CONSUMER_IDS; *p; p++) if (*p == NODE_ID) isConsumer = true;
  if (isConsumer) {
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "/mesh/%c/temp", PRODUCER_ID);
    consumer.start(prefix, CONSUMER_PERIOD_MS, INTEREST_LIFETIME_MS);
  }
  help();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    fw.log("WIFI_LOST", "", nullptr, -1, 0, "");
    connectWifi();
  }
  int n;
  while ((n = udp.parsePacket()) > 0) {
    int len = udp.read(frameBuf, sizeof(frameBuf));
    if (len > 0) {
      fw.onFrame(frameBuf, (size_t)len);
      digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));  // blink on traffic
    }
  }
  handleSerial();
  if (!fw.failed()) consumer.poll();
  fw.poll();
}
