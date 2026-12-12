#!/usr/bin/env python3
"""Turns node logs into the measurement tables and figures of section 7.

Usage:
  analyze.py rtt      LOG [LOG ...]       RTT + satisfaction per consumer
  analyze.py traffic  LOG [LOG ...]       transmissions, cache hits, drops
  analyze.py failover LOG [LOG ...] [--fail-ms T]
  analyze.py memory   LOG [LOG ...]       table occupancy and free heap (STAT lines)
  analyze.py sim      results/sim         every table + figure for the simulator runs

For hardware, pass the log files of all boards of one experiment together
(e.g. logs/rtt_A.csv logs/rtt_B.csv ...). Board clocks are not synchronised; every
number below is computed from one node's own clock, so this is not a problem.
"""
import argparse
import csv
import glob
import os
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ndnlog import read_events, hop_counts  # noqa: E402


def pct(values, p):
    if not values:
        return float("nan")
    s = sorted(values)
    k = (len(s) - 1) * p / 100.0
    lo, hi = int(k), min(int(k) + 1, len(s) - 1)
    return s[lo] + (s[hi] - s[lo]) * (k - lo)


def rtt_table(events, producer="A"):
    hops = hop_counts(events, producer)
    per = {}
    for e in events:
        if e["event"] == "APP_TX":
            per.setdefault(e["node"], {"sent": 0, "sat": 0, "timeout": 0, "rtt": []})["sent"] += 1
        elif e["event"] == "SAT":
            d = per.setdefault(e["node"], {"sent": 0, "sat": 0, "timeout": 0, "rtt": []})
            d["sat"] += 1
            d["rtt"].append(int(e["kv"]["rtt_us"]) / 1000.0)
        elif e["event"] == "TIMEOUT":
            per.setdefault(e["node"], {"sent": 0, "sat": 0, "timeout": 0, "rtt": []})["timeout"] += 1
    rows = []
    for node, d in sorted(per.items()):
        r = d["rtt"]
        rows.append({
            "consumer": node, "hops": hops.get(node, ""), "sent": d["sent"], "satisfied": d["sat"],
            "timeouts": d["timeout"],
            "satisfaction_pct": round(100.0 * d["sat"] / d["sent"], 2) if d["sent"] else "",
            "rtt_mean_ms": round(statistics.mean(r), 2) if r else "",
            "rtt_median_ms": round(statistics.median(r), 2) if r else "",
            "rtt_p95_ms": round(pct(r, 95), 2) if r else "",
            "rtt_min_ms": round(min(r), 2) if r else "", "rtt_max_ms": round(max(r), 2) if r else "",
        })
    return rows, per


def traffic_table(events):
    c = {"tx_interest": 0, "tx_data": 0, "rx_total": 0, "cs_hits": 0, "dup_drops": 0, "unsolicited_drops": 0,
         "producer_interests": 0, "satisfied": 0, "retries": 0}
    for e in events:
        ev = e["event"]
        if ev == "TX":
            c["tx_interest" if e["pkt"] == "I" else "tx_data"] += 1
        elif ev == "RX":
            c["rx_total"] += 1
        elif ev == "CS_HIT":
            c["cs_hits"] += 1
        elif ev == "DROP" and e["info"] == "duplicate_nonce":
            c["dup_drops"] += 1
        elif ev == "DROP" and e["info"] == "unsolicited":
            c["unsolicited_drops"] += 1
        elif ev == "TO_PRODUCER":
            c["producer_interests"] += 1
        elif ev == "SAT":
            c["satisfied"] += 1
        elif ev == "RETRY":
            c["retries"] += 1
    c["tx_total"] = c["tx_interest"] + c["tx_data"]
    c["tx_per_satisfied"] = round(c["tx_total"] / c["satisfied"], 2) if c["satisfied"] else ""
    return c


def failover_row(events, fail_ms=None):
    """Recovery time = first Data for an Interest sent at/after the failure, minus failure time.
    Gap = longest time between two consecutive satisfied Interests at the consumer
    (needs no common clock, so it also works for hardware logs)."""
    killed = ""
    if fail_ms is None:
        for e in events:
            if e["event"] == "NODE_DOWN":
                fail_ms, killed = e["t_ms"], e["node"]
                break
    sats = [e for e in events if e["event"] == "SAT"]
    sent_at = {}
    for e in events:
        if e["event"] == "APP_TX":
            sent_at[(e["node"], e["name"])] = e["t_ms"]
    gap = 0
    for a, b in zip(sats, sats[1:]):
        if a["node"] == b["node"]:
            gap = max(gap, b["t_ms"] - a["t_ms"])
    recovery = ""
    lost = ""
    if fail_ms is not None:
        for s in sats:
            t_sent = sent_at.get((s["node"], s["name"]))
            if t_sent is not None and t_sent >= fail_ms:
                recovery = s["t_ms"] - fail_ms
                break
        lost = sum(1 for e in events if e["event"] == "TIMEOUT" and e["t_ms"] >= fail_ms)
    return {"killed": killed, "fail_ms": fail_ms if fail_ms is not None else "",
            "recovery_ms": recovery, "longest_gap_ms": gap, "timeouts_after_fail": lost}


def memory_table(events):
    rows = {}
    for e in events:
        if e["event"] != "STAT":
            continue
        kv = e["kv"]
        r = rows.setdefault(e["node"], {"node": e["node"], "pit_max": 0, "fib_max": 0, "cs_max": 0,
                                        "txq_max": 0, "heap_min": None, "size": ""})
        for key in ("pit", "fib", "cs", "txq"):
            used, cap = kv[key].split("/")
            used = max(int(used), int(kv.get(key + "_peak", 0)))
            r[key + "_max"] = max(r[key + "_max"], used)
            r[key + "_cap"] = int(cap)
        heap = int(kv.get("heap", "-1"))
        if heap >= 0:
            r["heap_min"] = heap if r["heap_min"] is None else min(r["heap_min"], heap)
    out = []
    for n, r in sorted(rows.items()):
        out.append({"node": n,
                    "pit_max": f'{r["pit_max"]}/{r.get("pit_cap", "")}',
                    "fib_max": f'{r["fib_max"]}/{r.get("fib_cap", "")}',
                    "cs_max": f'{r["cs_max"]}/{r.get("cs_cap", "")}',
                    "txq_max": f'{r["txq_max"]}/{r.get("txq_cap", "")}',
                    "free_heap_min": r["heap_min"] if r["heap_min"] is not None else "n/a"})
    return out


def write_csv(path, rows):
    if not rows:
        return
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print(f"wrote {path}")


def print_rows(rows):
    for r in rows:
        print(", ".join(f"{k}={v}" for k, v in r.items()))


# ---------------------------------------------------------------- figures

BLUE, ORANGE, AQUA = "#257de0", "#f47230", "#00b894"  # fixed categorical order
TEXT, TEXT2 = "#191919", "#666666"


def _style(ax):
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)
    for s in ("left", "bottom"):
        ax.spines[s].set_color("#bbbbbb")
    ax.tick_params(colors=TEXT2)
    ax.grid(axis="y", color="#eeeeee", linewidth=0.8)
    ax.set_axisbelow(True)


def make_figures(sim_dir, fig_dir, label):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    os.makedirs(fig_dir, exist_ok=True)

    # RTT CDF per hop count
    fig, ax = plt.subplots(figsize=(6, 3.4))
    for color, node in zip((BLUE, ORANGE, AQUA), "BDE"):
        f = os.path.join(sim_dir, f"rtt_{node}.csv.gz")
        if not os.path.exists(f):
            continue
        ev = read_events([f])
        _, per = rtt_table(ev)
        r = sorted(per[node]["rtt"])
        hops = hop_counts(ev)[node]
        ys = [(i + 1) / len(r) for i in range(len(r))]
        ax.step(r, ys, where="post", color=color, linewidth=2, label=f"{hops} hop{'s' if hops > 1 else ''} ({node})")
    _style(ax)
    ax.set_xlabel("RTT (ms)", color=TEXT)
    ax.set_ylabel("fraction of Interests", color=TEXT)
    ax.set_title(f"RTT distribution by hop count ({label})", color=TEXT, fontsize=11)
    ax.legend(frameon=False)
    fig.tight_layout()
    fig.savefig(os.path.join(fig_dir, "rtt_cdf.png"), dpi=150)
    plt.close(fig)

    # Transmissions: flood vs learning, CS on vs off
    bars = []
    for name, f in (("flooding", "strategy_flood"), ("self-learning", "strategy_learn"),
                    ("CS off", "cs_off"), ("CS on", "cs_on")):
        p = os.path.join(sim_dir, f + ".csv.gz")
        if os.path.exists(p):
            t = traffic_table(read_events([p]))
            bars.append((name, t["tx_per_satisfied"]))
    if bars:
        fig, ax = plt.subplots(figsize=(6, 3.2))
        xs = range(len(bars))
        colors = [BLUE, BLUE, ORANGE, ORANGE][:len(bars)]
        ax.bar(xs, [b[1] for b in bars], width=0.55, color=colors)
        for x, b in zip(xs, bars):
            ax.text(x, b[1], f"{b[1]:.1f}", ha="center", va="bottom", color=TEXT, fontsize=9)
        ax.set_xticks(list(xs))
        ax.set_xticklabels([b[0] for b in bars], color=TEXT)
        _style(ax)
        ax.set_ylabel("frames sent per satisfied Interest", color=TEXT)
        ax.set_title(f"Network load ({label})", color=TEXT, fontsize=11)
        fig.tight_layout()
        fig.savefig(os.path.join(fig_dir, "transmissions.png"), dpi=150)
        plt.close(fig)

    # Failover timeline (first learning run)
    p = os.path.join(sim_dir, "failover_learn_1.csv.gz")
    if os.path.exists(p):
        ev = read_events([p])
        fail = next((e["t_ms"] for e in ev if e["event"] == "NODE_DOWN"), None)
        sats = [(e["t_ms"] / 1000.0, int(e["kv"]["rtt_us"]) / 1000.0) for e in ev if e["event"] == "SAT"]
        tos = [e["t_ms"] / 1000.0 for e in ev if e["event"] == "TIMEOUT"]
        fig, ax = plt.subplots(figsize=(6, 3.2))
        ax.plot([s[0] for s in sats], [s[1] for s in sats], "o", color=BLUE, markersize=3, label="satisfied Interest")
        if tos:
            ax.plot(tos, [0] * len(tos), "x", color=ORANGE, markersize=7, label="timeout")
        if fail is not None:
            ax.axvline(fail / 1000.0, color=TEXT2, linewidth=1, linestyle="--")
            ax.text(fail / 1000.0, ax.get_ylim()[1] * 0.95, " next hop switched off", color=TEXT2, fontsize=8, va="top")
            ax.set_xlim(fail / 1000.0 - 5, fail / 1000.0 + 5)
        _style(ax)
        ax.set_xlabel("time (s)", color=TEXT)
        ax.set_ylabel("RTT (ms)", color=TEXT)
        ax.set_title(f"Failure of an intermediate node ({label})", color=TEXT, fontsize=11)
        ax.legend(frameon=False, loc="upper left")
        fig.tight_layout()
        fig.savefig(os.path.join(fig_dir, "failover.png"), dpi=150)
        plt.close(fig)


def run_sim(sim_dir, fig_dir):
    def f(name):
        return os.path.join(sim_dir, name + ".csv.gz")

    rows = []
    for node in "BDE":
        if os.path.exists(f("rtt_" + node)):
            r, _ = rtt_table(read_events([f("rtt_" + node)]))
            rows += [x for x in r if x["consumer"] == node]
    write_csv(os.path.join(sim_dir, "summary_rtt.csv"), rows)

    rows = []
    for mode in ("on", "off"):
        ev = read_events([f("cs_" + mode)])
        t = traffic_table(ev)
        r, _ = rtt_table(ev)
        for x in r:
            rows.append({"cs": mode, "consumer": x["consumer"], "rtt_mean_ms": x["rtt_mean_ms"],
                         "rtt_median_ms": x["rtt_median_ms"], "satisfaction_pct": x["satisfaction_pct"],
                         "tx_total": t["tx_total"], "tx_per_satisfied": t["tx_per_satisfied"], "cs_hits": t["cs_hits"],
                         "interests_at_producer": t["producer_interests"]})
    write_csv(os.path.join(sim_dir, "summary_cs.csv"), rows)

    rows = []
    for s in ("flood", "learn"):
        ev = read_events([f("strategy_" + s)])
        t = traffic_table(ev)
        r, _ = rtt_table(ev)
        rows.append({"strategy": s, "satisfaction_pct": r[0]["satisfaction_pct"], "rtt_mean_ms": r[0]["rtt_mean_ms"],
                     "tx_interest": t["tx_interest"], "tx_data": t["tx_data"], "tx_total": t["tx_total"],
                     "tx_per_satisfied": t["tx_per_satisfied"], "rx_total": t["rx_total"],
                     "duplicate_drops": t["dup_drops"],
                     "unsolicited_drops": t["unsolicited_drops"]})
    write_csv(os.path.join(sim_dir, "summary_strategy.csv"), rows)

    rows = []
    for p in sorted(glob.glob(os.path.join(sim_dir, "failover_*.csv.gz"))):
        run = os.path.basename(p).replace(".csv.gz", "")
        row = {"run": run}
        row.update(failover_row(read_events([p])))
        rows.append(row)
    write_csv(os.path.join(sim_dir, "summary_failover.csv"), rows)

    if os.path.exists(f("longrun")):
        ev = read_events([f("longrun")])
        write_csv(os.path.join(sim_dir, "summary_memory.csv"), memory_table(ev))
        r, _ = rtt_table(ev)
        write_csv(os.path.join(sim_dir, "summary_longrun.csv"), r)

    make_figures(sim_dir, fig_dir, "simulation")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["rtt", "traffic", "failover", "memory", "sim"])
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--producer", default="A")
    ap.add_argument("--fail-ms", type=int, default=None, help="failure time on the consumer's clock")
    ap.add_argument("--out", help="write the table to this CSV file")
    ap.add_argument("--figures", default="docs/figures")
    a = ap.parse_args()
    if a.what == "sim":
        run_sim(a.paths[0], a.figures)
        return
    ev = read_events(a.paths)
    if a.what == "rtt":
        rows, _ = rtt_table(ev, a.producer)
    elif a.what == "traffic":
        rows = [traffic_table(ev)]
    elif a.what == "failover":
        rows = [failover_row(ev, a.fail_ms)]
    else:
        rows = memory_table(ev)
    print_rows(rows)
    if a.out:
        write_csv(a.out, rows)


if __name__ == "__main__":
    main()
