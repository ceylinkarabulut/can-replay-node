"""Sends a candump log to the ESP32, which plays it back on a real CAN bus.

    python replay.py COM5 session.log
    python replay.py COM5 session.log --id 100 --id 111 --speed 0.5 --loop 3

Needs pyserial (pip install pyserial).
"""
from __future__ import annotations

import argparse
import re
import sys

LINE = re.compile(r"^\((\d+)\.(\d{1,6})\)\s+\S+\s+([0-9A-Fa-f]{3}|[0-9A-Fa-f]{8})#((?:[0-9A-Fa-f]{2}){0,8})(?:\s+[RT])?$")


def read_log(path, ids=None):
    """-> [(t_us, "100#0011..")] sorted by time and starting at 0, and the number of skipped lines.

    Remote frames, CAN FD frames and broken lines are skipped.
    """
    frames, skipped = [], 0
    with open(path, encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            m = LINE.match(line)
            if not m:
                skipped += 1
                continue
            if ids and int(m.group(3), 16) not in ids:
                continue
            t = int(m.group(1)) * 1_000_000 + int(m.group(2).ljust(6, "0"))
            frames.append((t, f"{m.group(3)}#{m.group(4)}".upper()))
    frames.sort(key=lambda fr: fr[0])        # stable, frames with the same time keep their order
    if frames:
        t0 = frames[0][0]
        frames = [(t - t0, body) for t, body in frames]
    return frames, skipped


def schedule(frames, speed=1.0, loops=1):
    """Applies speed and repetition. Repeats are joined with the average gap of the log."""
    if not frames:
        return
    length = frames[-1][0]
    gap = length // max(len(frames) - 1, 1)
    for n in range(loops):
        start = n * (length + gap)
        for t, body in frames:
            yield int((start + t) / speed), body


def bus_load(frames, bitrate=500_000):
    """Average share of the bus the log needs, with worst-case bit stuffing."""
    if len(frames) < 2:
        return 0.0
    bits = 0
    for _, body in frames:
        cid, data = body.split("#")
        n = 4 * len(data)
        header = 54 if len(cid) == 8 else 34       # bits that can be stuffed, without data
        bits += header + n + (header + n - 1) // 4 + 13
    return bits / (frames[-1][0] / 1e6) / bitrate


class NodeError(RuntimeError):
    pass


def play(port, frames, progress=None):
    """Runs one session. `port` needs readline() -> bytes (b"" on timeout) and write(bytes)."""

    def reply():
        raw = port.readline()
        if not raw:
            raise NodeError("the node stopped answering")
        return raw.decode("ascii", errors="replace").strip()

    port.write(b"\nR\n")                            # the empty line ends whatever was sent before
    for _ in range(50):                             # skip boot messages
        text = reply()
        if text.startswith("ERR"):
            raise NodeError(text)
        if text.startswith("READY "):
            window = int(text.split()[1])
            break
    else:
        raise NodeError("no READY from the node")

    source = iter(frames)
    written = finished = 0
    more = True
    while True:
        batch = []
        while more and written - finished < window:
            item = next(source, None)
            if item is None:
                more = False
                batch.append("E\n")
            else:
                batch.append(f"F{item[0]},{item[1]}\n")
                written += 1
        if batch:
            port.write("".join(batch).encode("ascii"))
        text = reply()
        if text.startswith("C"):
            finished = int(text[1:])
            if progress:
                progress(finished)
        elif text.startswith("DONE "):
            return {k: int(v) for k, v in (p.split("=") for p in text.split()[1:])}
        elif text.startswith("ERR"):
            raise NodeError(text)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("port", help="serial port, e.g. COM5 or /dev/ttyUSB0")
    ap.add_argument("log", help="candump -L log")
    ap.add_argument("--id", action="append", type=lambda s: int(s, 16), metavar="HEX",
                    help="only replay this id (can be repeated)")
    ap.add_argument("--speed", type=float, default=1.0, help="2 = twice as fast")
    ap.add_argument("--loop", type=int, default=1, metavar="N", help="play the log N times")
    args = ap.parse_args(argv)
    if args.speed <= 0 or args.loop < 1:
        ap.error("--speed and --loop must be positive")

    frames, skipped = read_log(args.log, set(args.id) if args.id else None)
    if not frames:
        sys.exit("no frames to replay")
    load = bus_load(frames) * args.speed
    print(f"{len(frames)} frames, {frames[-1][0] / 1e6:.1f} s, {skipped} lines skipped, "
          f"bus load up to {load:.0%}")
    if load > 0.9:
        print("warning: this is more than the bus can carry, frames will be late", file=sys.stderr)

    import serial

    total = len(frames) * args.loop
    with serial.Serial(args.port, 921600, timeout=10) as port:
        try:
            result = play(port, schedule(frames, args.speed, args.loop),
                          lambda n: print(f"\r{n}/{total}", end="", flush=True))
        except NodeError as e:
            sys.exit(f"\n{e}")
        except KeyboardInterrupt:
            port.write(b"\nR\nE\n")                 # empties the buffer, the node stops sending
            sys.exit("\nstopped")
    print(f"\rsent {result['sent']}, rejected {result['bad']}, "
          f"late by {result['avg_late_us']} us on average, {result['max_late_us']} us at most")


if __name__ == "__main__":
    main()
