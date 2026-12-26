"""PC side tests. The end-to-end ones talk to the real node code, built as a PC program (sim/)."""
import os
import random
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).parent.parent
sys.path.insert(0, str(ROOT))
import replay  # noqa: E402

SIM = Path(os.environ.get("SIM", ROOT / ".pio/build/sim/program"))


class SimPort:
    """Looks like a serial port, but the node is a process."""

    def __init__(self, bus):
        self.p = subprocess.Popen([str(SIM), str(bus)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def write(self, data):
        self.p.stdin.write(data)
        self.p.stdin.flush()

    def readline(self):
        return self.p.stdout.readline()

    def close(self):
        self.p.stdin.close()
        self.p.wait(10)


@pytest.fixture
def run(tmp_path):
    def _run(frames):
        bus = tmp_path / "bus.log"
        port = SimPort(bus)
        result = replay.play(port, frames)
        port.close()
        return result, replay.read_log(bus)[0]
    return _run


def write(path, text):
    path.write_text(text, encoding="ascii")
    return path


def test_read_log(tmp_path):
    log = write(tmp_path / "a.log",
                "(100.500000) can0 101#0011\n"
                "(100.000000) can0 100#aabb\n"       # not sorted
                "(100.6) can0 18DB33F1#02 R\n"       # short fraction, direction flag
                "(100.700000) can0 100#R\n"          # remote frame
                "(100.700000) can0 100##1AABB\n"     # CAN FD
                "rubbish\n\n")
    frames, skipped = replay.read_log(log)
    assert frames == [(0, "100#AABB"), (500000, "101#0011"), (600000, "18DB33F1#02")]
    assert skipped == 3
    assert replay.read_log(log, {0x101})[0] == [(0, "101#0011")]


def test_schedule_speed_and_loop():
    frames = [(0, "100#"), (1000, "101#"), (2000, "102#")]
    assert [t for t, _ in replay.schedule(frames, speed=2)] == [0, 500, 1000]
    assert [t for t, _ in replay.schedule(frames, loops=2)] == [0, 1000, 2000, 3000, 4000, 5000]
    assert list(replay.schedule([])) == []


def test_bus_load():
    frames = [(i * 1000, "100#" + "00" * 8) for i in range(1001)]       # 1000 frames/s, 135 bits each
    assert replay.bus_load(frames) == pytest.approx(0.27, abs=0.001)


def test_silent_node_is_an_error():
    class Dead:
        def write(self, data): pass
        def readline(self): return b""
    with pytest.raises(replay.NodeError):
        replay.play(Dead(), [(0, "100#00")])


def test_every_frame_arrives_with_its_timing(run):
    rng = random.Random(1)
    t, frames = 0, []
    for _ in range(5000):                            # about ten times the buffer of the node
        cid = f"{rng.randrange(0x800):03X}" if rng.random() < 0.9 else f"{rng.randrange(1 << 29):08X}"
        frames.append((t, cid + "#" + rng.randbytes(rng.randrange(9)).hex().upper()))
        t += rng.choice([0, 150, 400, 2500])
    result, bus = run(frames)
    assert result["sent"] == 5000 and result["bad"] == 0
    assert bus == frames


def test_shorter_than_the_buffer(run):
    frames = [(0, "100#01"), (10000, "100#02"), (20000, "100#03")]
    result, bus = run(frames)
    assert bus == frames and result["sent"] == 3


def test_fst_telemetry_session(run, tmp_path):
    """A simulated lap from fst-telemetry decodes to the same signals after the replay."""
    pytest.importorskip("fsttelem")
    import numpy as np
    from fsttelem.logfile import load

    src = tmp_path / "session.log"
    subprocess.run([sys.executable, "-m", "fsttelem", "simulate", "--laps", "1", "--out", str(src)], check=True)
    frames, skipped = replay.read_log(src)
    result, bus = run(frames)
    assert skipped == 0 and result["sent"] == len(frames) and bus == frames

    a, b = load(src), load(tmp_path / "bus.log")
    n = min(len(a), len(b))
    assert abs(len(a) - len(b)) <= 1
    # one grid step (10 ms) of rounding is allowed, the values themselves must be the same
    assert np.nanmax(np.abs(a["rpm"][:n] - b["rpm"][:n])) <= np.nanmax(np.abs(np.diff(a["rpm"])))
