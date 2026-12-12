"""Reading node logs (from the Pico serial port, the UDP node or the simulator).

Every log line has the columns  t_ms,node,event,pkt,name,peer,nonce,info
Lines that do not look like that (Wi-Fi messages, comments starting with '#') are skipped.
Files may be plain .csv or .csv.gz.
"""
import csv
import gzip
import io
from collections import deque

COLUMNS = ["t_ms", "node", "event", "pkt", "name", "peer", "nonce", "info"]


def _open(path):
    if str(path).endswith(".gz"):
        return io.TextIOWrapper(gzip.open(path, "rb"), encoding="utf-8", errors="replace")
    return open(path, encoding="utf-8", errors="replace")


def read_events(paths):
    """Returns a list of dicts sorted by time (stable, so per-node order is kept)."""
    events = []
    for path in paths:
        with _open(path) as f:
            for row in csv.reader(f):
                if len(row) != 8 or not row[0].strip().isdigit():
                    continue
                e = dict(zip(COLUMNS, row))
                e["t_ms"] = int(e["t_ms"])
                e["kv"] = parse_info(e["info"])
                events.append(e)
    events.sort(key=lambda e: e["t_ms"])
    return events


def parse_info(info):
    out = {}
    for part in info.split(";"):
        if "=" in part:
            k, v = part.split("=", 1)
            out[k] = v
    return out


def hop_counts(events, producer="A"):
    """Hop distance from the producer, from the neighbor lists in the BOOT lines."""
    adj = {}
    for e in events:
        if e["event"] == "BOOT" and "neighbors" in e["kv"]:
            adj[e["node"]] = list(e["kv"]["neighbors"])
    dist = {producer: 0}
    q = deque([producer])
    while q:
        n = q.popleft()
        for m in adj.get(n, []):
            if m not in dist:
                dist[m] = dist[n] + 1
                q.append(m)
    return dist
