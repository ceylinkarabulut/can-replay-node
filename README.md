# can-replay-node

[![build](https://github.com/ceylinkarabulut/can-replay-node/actions/workflows/build.yml/badge.svg)](https://github.com/ceylinkarabulut/can-replay-node/actions/workflows/build.yml)

An ESP32 that plays a recorded CAN log back on a real CAN bus, with the original timing. A dashboard, a
logger or another ECU on the bench then sees the same traffic it would see in the car.

I wrote it to test the receiving side of [fst-telemetry](https://github.com/ceylinkarabulut/fst-telemetry)
over a real bus instead of from a file. It works with any `candump -L` log.

**Status:** the firmware compiles in CI and the node logic is tested on a PC, end to end with the PC tool.
It has **not been tested on a real bus yet**.

> **Bench only.** The node sends every frame in the log. Never connect it to a car: replayed frames can
> look like real commands to the car's ECUs.

## How it works

```
session.log --> replay.py --USB serial 921600--> ESP32: buffer + clock --CAN 500 kbit/s--> device under test
```

USB serial is far too irregular to time CAN frames from the PC. So the PC only keeps a buffer of 512 frames
on the ESP32 filled, and the ESP32 decides when each frame is due from its own microsecond clock.

- **Flow control.** The node reports how many frames are finished and `replay.py` never has more than 512
  unfinished ones on the way, so the buffer cannot overflow.
- **No drift.** Every frame is timed from the start of the session, not from the frame before it. One late
  frame does not move the rest.
- **It tells you how good the replay was.** At the end the node reports how many frames it sent and how late
  they were, on average and at most. Late means handed to the CAN controller later than the log says. The
  time a frame waits for a busy bus after that is not included.

The protocol is plain text and described at the top of [`lib/replay/replay.h`](lib/replay/replay.h).

## Use

```bash
pio run -t upload                 # firmware
pip install pyserial

python replay.py COM5 session.log
python replay.py COM5 session.log --id 100 --id 111      # only these ids
python replay.py COM5 session.log --speed 0.5 --loop 3   # half speed, three times
```

The tool prints the bus load of the log first and warns if it does not fit on the bus.

## Wiring

| SN65HVD230 | ESP32 |
|---|---|
| 3V3 | 3V3 |
| GND | GND |
| CTX / D | GPIO21 |
| CRX / R | GPIO22 |

CANH and CANL go to the device under test. The bus needs a 120 ohm resistor at both ends (many modules have
one on the board) and at least one other node, because a CAN frame without an acknowledge counts as failed.

## Tests

```bash
pio test -e native                # node logic: parser, buffer, timing
pio run -e sim                    # the node as a PC program
pytest tests                      # replay.py against that program
```

The end-to-end tests send 5000 random frames through the real protocol and check that each one comes out
unchanged and at the right microsecond of a simulated clock. If fst-telemetry is installed, they also replay
a simulated lap and check that it decodes to the same signals.

## Limits

- Classic CAN at 500 kbit/s. Remote and CAN FD frames in the log are skipped.
- A frame that loses its place on a full bus is sent late, never dropped.
- The node sends, it does not record. Use a USB-CAN adapter and `candump` for that.

## Türkçe özet

Kaydedilmiş bir CAN logunu gerçek bir CAN hattında orijinal zamanlamasıyla tekrar oynatan ESP32 düğümü.
Araç olmadan, masada test yapmak için. Bilgisayarda uçtan uca test edildi, gerçek hatta henüz denenmedi.
**Arabaya bağlanmaz**, logdaki her mesajı hatta gönderir.

## License

MIT
