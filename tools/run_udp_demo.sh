#!/usr/bin/env bash
# Starts the 5-node reference mesh as 5 processes on this computer, talking real UDP
# multicast (224.0.23.170:56363) over the loopback interface. After 20 s node B is
# "switched off" to show failover. Logs go to logs/udp_demo/<node>.csv.
#   usage: tools/run_udp_demo.sh [seconds]      (default 40)
set -euo pipefail
cd "$(dirname "$0")/.."
DUR=${1:-40}
BIN=./build/ndn_udp_node
[ -x "$BIN" ] || { cmake -S . -B build && cmake --build build -j; }
OUT=logs/udp_demo
mkdir -p "$OUT"
declare -A PIDS FIFOS
start() {  # start <id> <extra args...>
  local id=$1; shift
  local fifo="$OUT/.$id.in"
  rm -f "$fifo"; mkfifo "$fifo"
  $BIN --id "$id" "$@" < "$fifo" > "$OUT/$id.csv" &
  PIDS[$id]=$!
  exec {fd}>"$fifo"; FIFOS[$id]=$fd
}
start A --producer
start B
start C
start D
start E --consumer /mesh/A/temp --period 500
trap 'kill ${PIDS[@]} 2>/dev/null; rm -f $OUT/.*.in' EXIT
echo "mesh running; at t=20 s the node that D routes through is switched off"
sleep 20
VICTIM=$(grep ',FIB_ADD,' "$OUT/D.csv" | tail -1 | cut -d, -f6)
VICTIM=${VICTIM:-B}
echo "switching off node $VICTIM"
echo k >&${FIFOS[$VICTIM]}
sleep $((DUR - 20))
for id in A B C D E; do echo s >&${FIFOS[$id]}; done
sleep 0.5
echo "satisfied: $(grep -c ',SAT,' $OUT/E.csv)  timeouts: $(grep -c ',TIMEOUT,' $OUT/E.csv)"
python3 tools/analyze.py failover $OUT/*.csv
