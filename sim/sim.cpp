// The node as a PC program: same protocol on stdin/stdout, and a file instead of the CAN bus.
// Usage: sim bus.log
// The clock is simulated and jumps to the next frame, so a long log replays in moments. The bus
// file shows the time each frame would have been sent.
#include <stdio.h>

#include "replay.h"

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  FILE *bus = fopen(argv[1], "w");
  if (!bus) return 2;

  static replay::Player player;
  replay::LineReader reader;
  uint64_t now = 1000000;
  uint32_t reported = 0;
  int c;
  while ((c = getchar()) != EOF) {
    const char *line = reader.feed((char)c);
    if (!line) continue;
    if (player.command(line) == replay::Player::Reply::READY) {
      reported = 0;
      printf("READY %u\n", (unsigned)replay::Queue::SIZE);
      fflush(stdout);
    }
    bool ended = line[0] == 'E';
    // Send at most one frame per line, so the buffer stays filled like it does on the ESP32.
    const replay::Frame *f = player.due(now);
    do {
      if (!f) break;
      fprintf(bus, "(%llu.%06llu) can0 ", (unsigned long long)(now / 1000000),
              (unsigned long long)(now % 1000000));
      fprintf(bus, f->extended ? "%08X#" : "%03X#", (unsigned)f->id);
      for (int i = 0; i < f->dlc; i++) fprintf(bus, "%02X", f->data[i]);
      fputc('\n', bus);
      player.sent(now);
      while (!(f = player.due(now)) && player.pending()) now++;
    } while (ended);
    if (player.done() - reported >= 32 || ended) {
      reported = player.done();
      printf("C%u\n", (unsigned)reported);
      fflush(stdout);
    }
    if (player.finished()) {
      printf("DONE sent=%u bad=%u max_late_us=%u avg_late_us=%u\n", (unsigned)player.sent_count(),
             (unsigned)player.bad_count(), (unsigned)player.max_late_us(),
             (unsigned)player.avg_late_us());
      fflush(stdout);
    }
  }
  fclose(bus);
  return 0;
}
