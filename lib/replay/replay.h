// The part of the node that does not depend on the hardware: reading the serial protocol,
// buffering frames and deciding when each one is due.
//
// PC -> node, one command per line:
//   R                          start a new session: empty the buffer, reset the counters
//   F<t_us>,<id>#<data>        frame, t_us = microseconds since the first frame of the log
//   E                          no more frames
// node -> PC:
//   READY <buffer size>        answer to R
//   C<n>                       n frame commands of this session are finished (sent or rejected),
//                              repeated every second when nothing happens
//   DONE sent=.. bad=.. max_late_us=.. avg_late_us=..
//
// The PC never has more than <buffer size> unfinished frames, so the buffer cannot overflow.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace replay {

struct Frame {
  uint64_t t_us;
  uint32_t id;
  bool     extended;   // written with 8 hex digits, like candump does
  uint8_t  dlc;
  uint8_t  data[8];
};

// Parses "<t_us>,<id>#<data>". False for anything that is not a complete classic CAN data frame.
bool parse_frame(const char *s, Frame &out);

class Queue {
 public:
  static constexpr uint16_t SIZE = 512;
  bool push(const Frame &f);
  const Frame *front() const { return count_ ? &buf_[head_] : nullptr; }
  void pop();
  void clear() { head_ = count_ = 0; }
  uint16_t count() const { return count_; }

 private:
  Frame    buf_[SIZE];
  uint16_t head_ = 0;
  uint16_t count_ = 0;
};

class Player {
 public:
  enum class Reply { NONE, READY, BAD };

  // Handles one line from the PC (without the line ending).
  Reply command(const char *line);

  // The frame that should go on the bus now, or nullptr. Playback starts when the buffer is half
  // full or the PC says there is no more, so a slow start of the serial link causes no gaps.
  const Frame *due(uint64_t now_us);
  // Call after the frame from due() was accepted by the CAN controller.
  void sent(uint64_t now_us);

  // True once, when the last frame of a session is out.
  bool finished();

  uint32_t done() const { return sent_ + bad_; }
  bool     pending() const { return queue_.count() > 0; }
  uint32_t sent_count() const { return sent_; }
  uint32_t bad_count() const { return bad_; }
  uint32_t max_late_us() const { return max_late_; }
  uint32_t avg_late_us() const { return sent_ ? (uint32_t)(sum_late_ / sent_) : 0; }

 private:
  Queue    queue_;
  bool     active_ = false;
  bool     ended_ = false;
  bool     playing_ = false;
  uint64_t start_us_ = 0;   // node time of t_us = 0
  uint32_t sent_ = 0;
  uint32_t bad_ = 0;
  uint32_t max_late_ = 0;
  uint64_t sum_late_ = 0;
};

// Collects characters into lines. A line that is too long comes out as "?", which is rejected.
class LineReader {
 public:
  // Returns the finished line, or nullptr if there is none yet.
  const char *feed(char c);

 private:
  char    buf_[64];
  uint8_t len_ = 0;
  bool    overflow_ = false;
};

}  // namespace replay
