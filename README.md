# NDN Mesh Network on Raspberry Pi Pico 2 W

A small Named Data Networking (NDN) forwarder for the Raspberry Pi Pico 2 W and a multi-hop
mesh built from 4–5 boards. Data is requested by name (`/mesh/A/temp/42`), carried hop by hop
through intermediate nodes, cached on the way, and the network keeps working when a node fails.

**Group:** Qunoo A K Taweel (student no. `__________`), Zeynep Arıcan (student no. `__________`)

The forwarder core is plain, portable C++. The same source files are compiled into
the Pico firmware, a PC simulator, a PC node that uses real UDP multicast, and the unit tests.

## Contents

| Path | What it is |
|---|---|
| `firmware/ndn_node/` | Arduino sketch for the Pico 2 W (`config.h` is the only file to edit) |
| `firmware/ndn_node/src/ndncore/` | Forwarder core: TLV, Interest/Data, PIT, FIB, CS, strategies, apps |
| `host/sim_main.cpp` | Discrete-time simulator of the whole mesh (runs the real core) |
| `host/udp_node.cpp` | One node as a PC process using real UDP multicast |
| `tests/test_core.cpp` | Unit tests |
| `tools/` | Experiment scripts, serial logger, log analysis and plots |
| `results/sim/` | Raw simulator logs (`.csv.gz`) and summary tables (`summary_*.csv`) |
| `docs/report.md`, `docs/rapor.md` | Project report (English, Turkish) |
| `docs/figures/` | Figures used in the report |

## How it works

* **Network:** every board joins the same 2.4 GHz Wi-Fi network as a station. NDN packets are
  sent in UDP to the NDN multicast group `224.0.23.170:56363` (or UDP broadcast on the same port
  if the access point drops multicast).
* **Multi-hop:** every board hears every other board, so each one only accepts frames from its
  configured neighbors (`TOPOLOGY` in `config.h`). Reference topology: `A-B, A-C, B-D, C-D, D-E`.
* **Packets:** NDN Packet Format v0.3 TLV (Interest, Data, DigestSha256 signature). Each packet
  is wrapped in an NDNLPv2 `LpPacket` with two extra header fields: the sender node id (for the
  neighbor filter) and an optional destination id (used to send to one learned next hop). The
  field numbers are in the "ignore if unknown" range, so standard NDN tools can still read them.
* **Forwarder:** PIT, FIB and CS with sizes fixed at compile time (`ndn_config.h`), Nonce-based
  duplicate suppression with a Dead Nonce List, HopLimit, dropping of unsolicited Data, and a random
  5–50 ms delay before every transmission.
* **Strategies:** *flooding*, and *self-learning*: the neighbor that brings back Data is stored
  in the FIB and later Interests go only to it. If no Data arrives in time (srtt + 4·rttvar), the
  route is removed and the Interest is flooded again, so failover needs no manual action.
* **Apps:** node A publishes the RP2350 internal temperature at `/mesh/A/temp/<seq>` (and
  `/mesh/A/ping/<seq>`); consumer nodes request it periodically and log the RTT.

## Running on the Pico 2 W boards

1. Install the Arduino IDE 2 and add this URL in *File → Preferences → Additional boards manager URLs*:
   `https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json`
   Then install **Raspberry Pi Pico/RP2040/RP2350** in the Boards Manager.
2. Open `firmware/ndn_node/ndn_node.ino`. Select the board **Raspberry Pi Pico 2W**.
3. Edit `config.h`: Wi-Fi name and password, `NODE_ID` (`'A'`…`'E'`), and which nodes are consumers.
   With 4 boards use `TOPOLOGY "A-B,A-C,B-D,C-D"` and `CONSUMER_IDS "D"`.
4. Upload to each board, changing only `NODE_ID` between boards.
5. Open the serial monitor at 115200 baud. Commands (send one letter):

| Key | Action |
|---|---|
| `s` | print statistics (table occupancy, free heap, counters) |
| `k` | switch the node off / on (failure test without unplugging) |
| `f` / `l` | flooding / self-learning strategy |
| `c` | Content Store on / off |
| `p` | start / stop the consumer on this node |
| `m` | consumer repeats 10 names (cache test) |

The access point must allow client-to-client traffic (client isolation off). If nothing is
received, set `USE_BROADCAST 1`.

### Recording the measurements

Connect the boards to one computer and record all serial ports at once:

```
pip install pyserial matplotlib
python3 tools/serial_logger.py --out logs/rtt_E A=/dev/ttyACM0 B=/dev/ttyACM1 C=/dev/ttyACM2 D=/dev/ttyACM3 E=/dev/ttyACM4
```

Type `<node> <key>` while it runs (for example `B k` switches B off, `* f` switches every board
to flooding). Then analyse the logs of one run:

```
python3 tools/analyze.py rtt      logs/rtt_E/*.csv
python3 tools/analyze.py traffic  logs/flood/*.csv
python3 tools/analyze.py failover logs/failover/*.csv
python3 tools/analyze.py memory   logs/longrun/*.csv
```

| Measurement | Procedure |
|---|---|
| RTT 1/2/3 hops | Consumer only on B, then only on D, then only on E (`p`), ≥ 100 Interests each |
| Satisfaction rate | Printed by `analyze.py rtt` for every run |
| Content Store | Start consumer on D, 3 s later on E. Repeat after `* c` (CS off) |
| Flooding vs learning | Same run after `* f` and after `* l`; compare `tx_total` |
| Recovery time | Consumer on E, then switch off the node D routes through (`B k` or unplug it) |
| Memory | `* s` during a 10-minute run; free heap and table peaks are in the `STAT` lines |

## Running on a PC (no boards needed)

Needs CMake, a C++14 compiler and Python 3 with matplotlib.

```
cmake -S . -B build && cmake --build build -j
./build/test_core                      # unit tests
./tools/run_udp_demo.sh                # 5 processes, real UDP multicast, one node fails at 20 s
./tools/run_sim_experiments.sh         # all measurements in the simulator -> results/sim/
python3 tools/analyze.py sim results/sim --figures docs/figures
```

The simulator models the shared Wi-Fi channel as 1.5 ms + exponential(1 ms) delay with 1 %
frame loss and no collisions. Its numbers show that the logic works; they are not hardware results.

## Log format

Every node prints one CSV line per event:

```
t_ms,node,event,pkt,name,peer,nonce,info
3002,D,RX,I,/mesh/A/temp/1,E,6b63aa0b,hop=8
3002,D,FWD,I,/mesh/A/temp/1,B,6b63aa0b,unicast
3123,D,RX,D,/mesh/A/temp/1,B,,
3130,E,SAT,D,/mesh/A/temp/1,app,,rtt_us=129750;content=27.03
```

Main events: `RX`, `TX`, `FWD`, `DROP` (reason in `info`: `duplicate_nonce`, `hop_limit`,
`unsolicited`, `pit_full`, …), `CS_HIT`, `PIT_AGG`, `PIT_EXPIRE`, `FIB_ADD`, `FIB_DEL`, `RETRY`,
`SAT` / `TIMEOUT` (consumer), `STAT` (every 10 s), `NODE_DOWN` / `NODE_UP`.
`t_ms` is the node's own clock (milliseconds since boot).

## Libraries and tools

* [Arduino-Pico](https://github.com/earlephilhower/arduino-pico) core (WiFi, WiFiUDP, lwIP, `analogReadTemp`)
* Arduino IDE / arduino-cli, CMake, GCC
* Python 3, matplotlib, pyserial
* NDN Packet Format v0.3 and NDNLPv2 specifications
* Claude (Anthropic), an AI assistant, was used for help during development

The forwarder (PIT, FIB, CS, strategies) and the TLV encoder/decoder are our own code; no NDN library is used.
