#include "replay.h"

namespace replay {

static int hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool parse_frame(const char *s, Frame &out) {
  uint64_t t = 0;
  int n = 0;
  for (; *s >= '0' && *s <= '9'; s++, n++) t = t * 10 + (uint64_t)(*s - '0');
  if (n == 0 || n > 15 || *s++ != ',') return false;

  uint32_t id = 0;
  for (n = 0; hex(*s) >= 0 && n < 9; s++, n++) id = (id << 4) | (uint32_t)hex(*s);
  if (*s++ != '#') return false;
  if (n == 3) {
    if (id > 0x7FF) return false;
  } else if (n != 8 || id > 0x1FFFFFFF) {
    return false;
  }

  uint8_t dlc = 0;
  while (*s) {
    int hi = hex(s[0]);
    int lo = hi < 0 ? -1 : hex(s[1]);
    if (lo < 0 || dlc == 8) return false;
    out.data[dlc++] = (uint8_t)(hi << 4 | lo);
    s += 2;
  }
  out.t_us = t;
  out.id = id;
  out.extended = n == 8;
  out.dlc = dlc;
  return true;
}

bool Queue::push(const Frame &f) {
  if (count_ == SIZE) return false;
  buf_[(head_ + count_) % SIZE] = f;
  count_++;
  return true;
}

void Queue::pop() {
  if (!count_) return;
  head_ = (head_ + 1) % SIZE;
  count_--;
}

Player::Reply Player::command(const char *line) {
  if (line[0] == 'R' && !line[1]) {
    queue_.clear();
    active_ = true;
    ended_ = playing_ = false;
    sent_ = bad_ = max_late_ = 0;
    sum_late_ = 0;
    return Reply::READY;
  }
  if (!active_) return Reply::NONE;
  if (line[0] == 'E' && !line[1]) {
    ended_ = true;
    return Reply::NONE;
  }
  Frame f;
  if (line[0] == 'F' && parse_frame(line + 1, f) && queue_.push(f)) return Reply::NONE;
  bad_++;
  return Reply::BAD;
}

const Frame *Player::due(uint64_t now_us) {
  const Frame *f = queue_.front();
  if (!f) return nullptr;
  if (!playing_) {
    if (!ended_ && queue_.count() < Queue::SIZE / 2) return nullptr;
    playing_ = true;
    start_us_ = now_us - f->t_us;
  }
  return now_us - start_us_ >= f->t_us ? f : nullptr;
}

void Player::sent(uint64_t now_us) {
  const Frame *f = queue_.front();
  if (!f) return;
  uint64_t late = now_us - start_us_ - f->t_us;
  if (late > 0xFFFFFFFFu) late = 0xFFFFFFFFu;
  if (late > max_late_) max_late_ = (uint32_t)late;
  sum_late_ += late;
  sent_++;
  queue_.pop();
}

bool Player::finished() {
  if (!active_ || !ended_ || queue_.count()) return false;
  active_ = false;
  return true;
}

const char *LineReader::feed(char c) {
  if (c == '\r') return nullptr;
  if (c != '\n') {
    if (len_ < sizeof(buf_) - 1) buf_[len_++] = c;
    else overflow_ = true;
    return nullptr;
  }
  buf_[len_] = 0;
  bool usable = len_ > 0;
  if (overflow_) buf_[0] = '?', buf_[1] = 0;   // still counts as one (bad) command
  len_ = 0;
  overflow_ = false;
  return usable ? buf_ : nullptr;
}

}  // namespace replay
