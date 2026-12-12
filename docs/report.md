# NDN-Based Mesh Network on Raspberry Pi Pico 2 W

**Design and Implementation of a Named Data Networking Forwarder on Resource-Constrained Nodes**

| Group member | Student number |
|---|---|
| Qunoo A K Taweel | `__________` |
| Zeynep Arıcan | `__________` |

> **Status of this report.** The design, implementation, unit tests and the simulation results
> are complete. Sections marked **[HARDWARE]** must be filled in with the numbers measured on the
> Pico 2 W boards; until then they contain the procedure and empty tables. Simulation numbers are
> always labelled as such and are not presented as hardware measurements.

## 1. Goal

We built a small NDN forwarder that runs on the Raspberry Pi Pico 2 W and used it to form a
multi-hop mesh of 5 nodes (4 in the reduced setup). A consumer requests a sensor reading by
name, intermediate nodes forward the Interest and return the Data, and we measure delay,
success rate, the effect of caching, the cost of the two forwarding strategies and the recovery
time after a node failure.

## 2. System architecture

### 2.1 Network setup

The CYW43439 radio of the Pico 2 W cannot be a station and an access point at the same time and
has no ad-hoc or 802.11s mode, so the mesh is built at the NDN layer. All boards connect to one
2.4 GHz access point as stations. Every NDN packet is sent as a UDP datagram to the NDN multicast
group 224.0.23.170, port 56363; a compile-time option switches to UDP broadcast on the same port
for access points that do not forward multicast.

On this network every node hears every other node. Multi-hop behaviour is created with a
**neighbor filter**: each node accepts frames only from the neighbors listed in its topology
string and silently drops the rest. The reference topology is `A-B, A-C, B-D, C-D, D-E`
(Figure 1 of the assignment); E reaches A in three hops through two disjoint paths (via B or C).
Changing the topology needs no code change, only the `TOPOLOGY` string.

### 2.2 Link frame

To filter by neighbor, the receiver must know who sent a frame. The source IP address is not
suitable because addresses are assigned by DHCP. We therefore wrap every NDN packet in an NDNLPv2
`LpPacket` (type 0x64) with two one-byte header fields and the packet as `Fragment` (0x50):

| Field | TLV type | Meaning |
|---|---|---|
| SenderId | 0x0380 (896) | node id of the sender ('A' … 'E') |
| DestId | 0x0384 (900) | 0 = all neighbors, otherwise the only node that should process the frame |
| Fragment | 0x50 | the Interest or Data TLV |

Both type numbers lie in the NDNLPv2 range 800–959 with the two lowest bits equal to 00, which
NDNLPv2 defines as "may be ignored if unknown", so standard NDN software can still parse the
frame. DestId lets the self-learning strategy send to a single next hop over the shared channel.
Bare Interest/Data packets (without LpPacket) are also accepted by the decoder.

### 2.3 Software components

| Component | Files | Description |
|---|---|---|
| Face | `ndn_node.ino` | WiFiUDP socket (multicast or broadcast) + neighbor filter in the forwarder |
| Packet layer | `tlv.*`, `packet.*`, `sha256.*` | TLV encoder/decoder, Name, Interest, Data, LpPacket |
| Forwarder | `tables.*`, `forwarder.*` | PIT, FIB, CS, Dead Nonce List, transmit queue, strategies |
| Applications | `apps.*` | temperature producer and periodic consumer |
| Logging | `Forwarder::log` | one timestamped CSV line per event on the USB serial port |

All forwarding code is written against a small `Platform` interface (time, random numbers,
send a frame, write a log line, free heap). The Pico firmware implements it with `time_us_64()`,
the hardware random generator, WiFiUDP and `Serial`; the PC programs implement it with a
simulated clock or with POSIX sockets. The same source files are therefore compiled for the
board and for the PC, which let us test the forwarder before the boards were available.

### 2.4 Naming

Names follow `/mesh/<node>/<service>/<seq>`. Node A serves `/mesh/A/temp/<seq>` with the
RP2350 internal temperature (`analogReadTemp()`, two decimals, FreshnessPeriod 2 s) and
`/mesh/A/ping/<seq>` with the text `pong`.

## 3. Packet layer

Interest and Data follow NDN Packet Format v0.3. We implemented the subset of Appendix A:
Name/GenericNameComponent, CanBePrefix, MustBeFresh, Nonce (4 bytes), InterestLifetime,
HopLimit (1 byte) for Interests; MetaInfo/FreshnessPeriod, Content, SignatureInfo/SignatureType
and SignatureValue for Data. Data is signed with **DigestSha256** (SignatureType 0); the receiver
recomputes the digest and drops Data whose digest does not match. VAR-NUMBER types and lengths
use the shortest encoding; NonNegativeIntegers use 1, 2, 4 or 8 bytes. Unknown non-critical
elements are skipped and unknown critical elements cause the packet to be rejected, as required by
the specification. The encoder never writes past its buffer: on overflow it reports an error.
A unit test compares the encoder output with hand-checked wire bytes.

## 4. Forwarder

### 4.1 Tables

All tables are statically allocated arrays whose sizes are set in `ndn_config.h`; nothing is
allocated with `new`/`malloc` at run time (requirement G3).

| Table | Entries | Size on RP2350 (bytes) | Replacement |
|---|---|---|---|
| PIT | 32 (≤ 4 downstream records each) | 5 504 | new Interests dropped when full |
| FIB | 16 | 1 920 | oldest learned entry |
| CS | 16 (≤ 320-byte packets) | 6 976 | least recently used |
| Dead Nonce List | 64 | 1 028 | ring buffer, 6 s lifetime |
| Transmit queue | 24 | ≈ 8 100 | — |
| **Forwarder object total** | | **24 024** | |

Sizes were obtained with `sizeof` using the ARM GCC compiler of the Arduino-Pico core. The whole
firmware (including the Wi-Fi driver and lwIP) uses 102 536 bytes of the 524 288 bytes of SRAM for
static data according to the compiler, and 357 112 bytes of flash.

### 4.2 Interest processing

1. **HopLimit (G4):** an Interest that arrives with HopLimit 0 is dropped; otherwise HopLimit is
   decremented. An Interest whose HopLimit becomes 0 may still be answered by the local CS or
   producer but is not forwarded. Consumers start with HopLimit 8.
2. **Duplicate suppression (G4):** if the same name and Nonce is already in a PIT entry or in the
   Dead Nonce List, the Interest is dropped. On a broadcast medium this happens constantly: when D
   floods an Interest, B and C forward it and D hears their copies again.
3. **Content Store:** on a hit, the cached Data is returned to the requesting neighbor.
4. **PIT:** if an entry with the same name already exists, a new downstream is added and the
   Interest is not forwarded again (aggregation). The same downstream with a new Nonce is treated as
   a retransmission and forwarded again.
5. **Local producer:** if a registered prefix matches, the application creates the Data.
6. **Strategy** decides where to send it (4.4).

### 4.3 Data processing

Data is first checked against the PIT. **Data without a matching PIT entry is dropped and not
cached (G5).** Otherwise it is stored in the CS, every matching PIT entry is consumed, the Nonces
are moved to the Dead Nonce List, and the Data is sent back: addressed to the single downstream
neighbor if there is one, or broadcast if several neighbors are waiting. Any Interest for the same
name still waiting in the transmit queue is cancelled.

### 4.4 Strategies

* **Flooding:** every Interest is sent to all neighbors (DestId 0). Loops and duplicates are
  removed by the Nonce check.
* **Self-learning** (after Shi et al., 2017): when Data arrives from neighbor X, the FIB entry
  for the name without its last component (e.g. `/mesh/A/temp`) is set to X. Later Interests under
  that prefix are sent only to X. For every FIB entry we keep a smoothed RTT and RTT variation in
  the same way as TCP. If no Data arrives within srtt + 4·rttvar + 50 ms (at least 250 ms),
  the route is deleted and the Interest is flooded again with a fresh Nonce. A fresh Nonce is
  needed because neighbors that already saw the old Nonce would otherwise drop the retry as a
  duplicate, even if they hold the Data in their CS. This retry is also the failover mechanism
  (G7): after the next hop fails, the first unanswered Interest triggers a flood, the Data comes
  back through the other path, and the FIB learns the new next hop.

### 4.5 Collision avoidance

Every transmission except the consumer's own first Interest is delayed by a uniformly random
5–50 ms (G6). This spreads the rebroadcasts of nodes that received the same frame at the same
moment, at the cost of an average 27.5 ms extra delay per transmission.

### 4.6 Logging

Each event is printed as `t_ms,node,event,pkt,name,peer,nonce,info` (G8): sent (`TX`) and
received (`RX`) packets, drops with a reason, cache hits, PIT and FIB changes, consumer results
(`SAT` with the RTT in microseconds, `TIMEOUT`) and a `STAT` line every 10 s with table occupancy,
peak occupancy, free heap and counters. The analysis scripts read these logs directly.

## 5. Test method

* **Unit tests** (`tests/test_core.cpp`, 48 checks): TLV and name encoding against known bytes,
  Interest/Data round trips, a corrupted signature, SHA-256 test vector, neighbor filter, HopLimit,
  duplicate Nonce, unsolicited Data, CS hit, PIT aggregation and expiry, self-learning, failover
  to the other neighbor, table limits, and a producer–consumer exchange.
* **Simulator** (`host/sim_main.cpp`): the five nodes run the real forwarder code in one process
  with a 0.25 ms clock. The shared Wi-Fi channel is modelled as a broadcast medium: every frame
  reaches every other node after 1.5 ms + an exponential delay with 1 ms mean, and each copy is
  lost with probability 1 %. Collisions, the Wi-Fi multicast rate and the Pico's processing time
  are **not** modelled.
* **PC network test** (`host/udp_node.cpp`): five processes exchange real UDP multicast on
  224.0.23.170:56363 through the operating system's network stack, with the same failover scenario.
* **Hardware [HARDWARE]:** five Pico 2 W boards with the procedures in the README.

## 6. Results

### 6.1 Simulation results

All numbers in this subsection come from the simulator (`tools/run_sim_experiments.sh`, raw
logs in `results/sim/`).

**RTT and satisfaction rate** (one consumer at a time, 150 Interests every 500 ms):

| Hops | Consumer | Satisfied | Mean (ms) | Median (ms) | 95th pct. (ms) |
|---|---|---|---|---|---|
| 1 | B | 150 / 150 (100 %) | 45.5 | 35.3 | 54.5 |
| 2 | D | 150 / 150 (100 %) | 100.8 | 93.9 | 128.4 |
| 3 | E | 147 / 150 (98 %) | 162.9 | 152.3 | 311.4 |

![RTT by hop count](figures/rtt_cdf.png)

Each additional hop adds about 60 ms. Most of it is the random rebroadcast delay (two
transmissions per hop, 27.5 ms each on average); the channel delay itself is only a few
milliseconds in the model. The long tail (5 % of Interests above 250 ms) consists of Interests
or Data lost on one hop and recovered by the self-learning retry.

**Content Store.** D requests `/mesh/A/temp/<seq>`, and E requests the same names starting 3 s
later (200 Interests each):

| CS | RTT at E, mean (ms) | Frames sent per satisfied Interest | Interests reaching producer A |
|---|---|---|---|
| off | 165.7 | 5.42 | 434 |
| on | 35.4 | 3.12 | 200 |

With the CS on, E's Interests are answered by D's cache one hop away, so E's RTT drops to the
one-hop value and the producer receives each name only once.

**Flooding vs. self-learning** (consumer E, 300 Interests):

| Strategy | Satisfied | Frames sent | Frames sent per satisfied Interest | Frames received | Duplicate Interests dropped |
|---|---|---|---|---|---|
| Flooding | 94.3 % | 2 059 | 7.28 | 3 213 | 1 171 |
| Self-learning | 100 % | 1 894 | 6.31 | 1 941 | 32 |

![Network load](figures/transmissions.png)

In this small topology the saving in transmitted frames is modest (13 %), because the flood only
has one extra branch (both B and C forward). The saving in received and processed frames is much
larger (40 %), because every flooded frame is heard by all neighbors and mostly discarded as a
duplicate. Flooding has a lower success rate in our implementation because it has no retry: a
lost Data frame always becomes a timeout, while self-learning recovers it by flooding again.

**Failure recovery.** Consumer E sends every 200 ms; at t = 60 s the node that D currently uses
as next hop (B or C) is switched off. Recovery time = time from the failure until the first Data
for an Interest sent after the failure.

| Strategy | Runs | Recovery time (ms) | Timeouts after failure |
|---|---|---|---|
| Self-learning | 10 | mean 405, min 304, max 551 | 3 in total |
| Flooding | 3 | 150–205 | (no route to repair) |

![Failover](figures/failover.png)

The recovery time of self-learning is roughly one retry timeout plus one 3-hop RTT. Flooding
does not need to repair anything because it always uses both paths.

**Stability and memory.** A 10-minute run (E, one Interest per second): 597 of 599 Interests
satisfied (99.7 %). Peak table occupancy: PIT 2 / 32, FIB 1 / 16, CS 16 / 16 (LRU replacement
active), transmit queue 2 / 24. No table overflow occurred.

### 6.2 Hardware results [HARDWARE]

To be filled in from the board logs (`python3 tools/analyze.py …`, see README).

| Measurement | Result |
|---|---|
| RTT 1 hop: mean / median / 95th (ms) | |
| RTT 2 hops: mean / median / 95th (ms) | |
| RTT 3 hops: mean / median / 95th (ms) | |
| Satisfaction rate per hop count | |
| CS on vs off: RTT at E, frames per Interest | |
| Flooding vs learning: frames sent / received | |
| Recovery time after switching off B (or C) | |
| Free heap (minimum) and table peaks | |
| 10-minute run: satisfied / sent | |

**Comparison with the simulation:** to be written after the measurements (expected differences:
Wi-Fi multicast is sent at a low basic rate through the access point, so per-hop delay and loss
are likely higher than in the model).

## 7. Problems and design decisions

* **Identifying the sender.** UDP source addresses change with DHCP, so the neighbor filter uses
  a node id carried in an NDNLPv2 header field instead.
* **Unicast on a broadcast channel.** Self-learning needs to send to one neighbor; the DestId
  field makes other nodes ignore the frame without needing their IP addresses.
* **Retry with the same Nonce failed.** Our first failover version re-flooded the Interest with
  the original Nonce. Nodes that had already seen it dropped the retry as a duplicate, even when
  they had the Data cached. Using a new Nonce for the retry fixed this.
* **Spurious retries.** A fixed retry timer fired too early because the random 5–50 ms delays make
  the RTT vary a lot. An adaptive timer (srtt + 4·rttvar) reduced unnecessary floods.
* **No NDN library for RP2350.** NDNph's Arduino port (esp8266ndn) does not support the RP2040/RP2350,
  so we wrote our own TLV encoder/decoder and SHA-256.
* **Testing without boards.** Keeping the forwarder independent of Arduino let us develop and test
  it on a PC first; the firmware only adds Wi-Fi, UDP, the sensor and the serial port.

## 8. Division of work [TO FILL IN]

| Member | Work |
|---|---|
| Qunoo A K Taweel | |
| Zeynep Arıcan | |

## 9. Used code, libraries and tools

* **Arduino-Pico** core by Earle F. Philhower III (WiFi, WiFiUDP, lwIP, `analogReadTemp`,
  `rp2040.getFreeHeap`, `rp2040.hwrand32`), via Arduino IDE / arduino-cli.
* **CMake** and **GCC** for the PC programs; **Python 3** with **matplotlib** (figures) and
  **pyserial** (serial logging).
* **NDN Packet Format v0.3** and **NDNLPv2** specifications for the wire format.
* **Claude** (Anthropic), an AI assistant, was used for help during development.
* No NDN library was used. The TLV codec, SHA-256, PIT, FIB, CS and strategies are our own code.

## 10. References

1. L. Zhang et al., "Named Data Networking," ACM SIGCOMM CCR, 44(3), 2014.
2. V. Jacobson et al., "Networking Named Content," ACM CoNEXT, 2009.
3. J. Shi, E. Newberry, B. Zhang, "On Broadcast-based Self-Learning in Named Data Networking," IFIP Networking, 2017.
4. NDN Packet Format Specification v0.3, https://docs.named-data.net/NDN-packet-spec/current
5. NDNLPv2, https://redmine.named-data.net/projects/nfd/wiki/NDNLPv2
6. Arduino-Pico documentation, https://arduino-pico.readthedocs.io
7. Raspberry Pi Pico series documentation, https://www.raspberrypi.com/documentation/microcontrollers/pico-series.html
