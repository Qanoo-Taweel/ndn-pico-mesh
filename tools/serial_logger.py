#!/usr/bin/env python3
"""Records the serial logs of several Pico boards at once into CSV files.

  python3 tools/serial_logger.py --out logs/run1 A=/dev/ttyACM0 B=/dev/ttyACM1 E=/dev/ttyACM2
  (Windows: A=COM3 B=COM4 ...)

While it runs you can send a command letter to a board by typing "<node> <letter>" and Enter,
for example "B k" switches node B off (failure test), "B k" again switches it back on,
"* s" asks every board for statistics. Ctrl+C stops recording.
Needs:  pip install pyserial
"""
import argparse
import os
import sys
import threading

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing: pip install pyserial")


def reader(name, port, path, stop):
    with open(path, "a", encoding="utf-8") as f:
        while not stop.is_set():
            try:
                line = port.readline().decode("utf-8", errors="replace").rstrip("\r\n")
            except serial.SerialException as e:
                print(f"[{name}] serial error: {e}")
                return
            if line:
                f.write(line + "\n")
                f.flush()
                if ",SAT," in line or ",TIMEOUT," in line or ",NODE_" in line or line.startswith("#"):
                    print(f"[{name}] {line}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ports", nargs="+", help="NODE=PORT, e.g. A=/dev/ttyACM0")
    ap.add_argument("--out", default="logs/run")
    ap.add_argument("--baud", type=int, default=115200)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    stop = threading.Event()
    ports = {}
    for spec in a.ports:
        name, dev = spec.split("=", 1)
        ports[name] = serial.Serial(dev, a.baud, timeout=0.5)
        path = os.path.join(a.out, f"{name}.csv")
        threading.Thread(target=reader, args=(name, ports[name], path, stop), daemon=True).start()
        print(f"recording {name} ({dev}) -> {path}")
    try:
        for cmd in sys.stdin:
            parts = cmd.split()
            if len(parts) != 2:
                print('type "<node> <letter>", e.g. "B k"')
                continue
            targets = ports.keys() if parts[0] == "*" else [parts[0]]
            for t in targets:
                if t in ports:
                    ports[t].write(parts[1][0].encode())
    except KeyboardInterrupt:
        pass
    stop.set()


if __name__ == "__main__":
    main()
