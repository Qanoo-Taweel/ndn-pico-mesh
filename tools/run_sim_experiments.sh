#!/usr/bin/env bash
# Runs every measurement of section 7 in the PC simulator and writes the logs to results/sim/.
# These are SIMULATION results (link model: 1.5 ms + exp(1 ms) delay, 1 % frame loss).
# Hardware results must be collected on the Pico boards (see README).
set -euo pipefail
cd "$(dirname "$0")/.."
SIM=./build/ndn_sim
OUT=results/sim
mkdir -p "$OUT"
[ -x "$SIM" ] || { cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j; }

# 1) RTT for 1, 2 and 3 hops: one consumer at a time (B = 1 hop, D = 2 hops, E = 3 hops), 150 Interests each.
for c in B D E; do
  $SIM --consumers $c --count 150 --period 500 --duration 80 --seed 11 --out $OUT/rtt_$c.csv
done

# 2) Content Store on/off: D and E both read the sensor stream (same names); E starts 3 s
#    after D, so E's Interests can be answered from D's cache instead of travelling to A.
for cs in on off; do
  $SIM --consumers DE --stagger 3 --count 200 --period 500 --duration 120 --cs $cs --seed 12 --out $OUT/cs_$cs.csv
done

# 3) Flooding vs self-learning: consumer E, 300 Interests.
for s in flood learn; do
  $SIM --consumers E --strategy $s --count 300 --period 500 --duration 160 --seed 13 --out $OUT/strategy_$s.csv
done

# 4) Failure recovery: consumer E every 200 ms; at t = 60 s the node D is routing through is switched off.
for seed in 1 2 3 4 5 6 7 8 9 10; do
  $SIM --consumers E --period 200 --duration 90 --kill-nexthop-of D@60 --seed $seed --out $OUT/failover_learn_$seed.csv
done
for seed in 1 2 3; do
  $SIM --consumers E --period 200 --duration 90 --strategy flood --kill B@60 --seed $seed --out $OUT/failover_flood_$seed.csv
done

# 5) Long run (10 minutes) for stability and table occupancy.
$SIM --consumers E --period 1000 --duration 600 --seed 14 --out $OUT/longrun.csv

gzip -f $OUT/*.csv
echo "done: logs in $OUT/"
