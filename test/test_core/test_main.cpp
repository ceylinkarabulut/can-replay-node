#include <stdio.h>
#include <unity.h>

#include "replay.h"

using namespace replay;

void setUp() {}
void tearDown() {}

void test_parse_standard_frame() {
  Frame f;
  TEST_ASSERT_TRUE(parse_frame("284001234,122#2A00FCff41041000", f));
  TEST_ASSERT_EQUAL_UINT32(284001234u, (uint32_t)f.t_us);
  TEST_ASSERT_EQUAL_HEX32(0x122, f.id);
  TEST_ASSERT_FALSE(f.extended);
  TEST_ASSERT_EQUAL(8, f.dlc);
  TEST_ASSERT_EQUAL_HEX8(0x2A, f.data[0]);
  TEST_ASSERT_EQUAL_HEX8(0xFF, f.data[3]);
}

void test_parse_extended_and_empty() {
  Frame f;
  TEST_ASSERT_TRUE(parse_frame("0,18DB33F1#0201", f));
  TEST_ASSERT_TRUE(f.extended);
  TEST_ASSERT_EQUAL_HEX32(0x18DB33F1, f.id);
  TEST_ASSERT_EQUAL(2, f.dlc);
  TEST_ASSERT_TRUE(parse_frame("0,7FF#", f));
  TEST_ASSERT_EQUAL(0, f.dlc);
}

void test_parse_rejects_garbage() {
  Frame f;
  const char *bad[] = {"", "12", ",100#00", "1,100", "1,800#00", "1,12#00", "1,FFFFFFFF#00",
                       "1,100#0", "1,100#0G", "1,100##100", "1,100#R", "1,100#001122334455667788"};
  for (const char *s : bad) TEST_ASSERT_FALSE_MESSAGE(parse_frame(s, f), s);
}

void test_queue_wraps_and_fills() {
  static Queue q;
  Frame f = {};
  for (int round = 0; round < 3; round++) {
    for (uint16_t i = 0; i < Queue::SIZE; i++) {
      f.id = i;
      TEST_ASSERT_TRUE(q.push(f));
    }
    TEST_ASSERT_FALSE(q.push(f));
    for (uint16_t i = 0; i < Queue::SIZE - 7; i++) {
      TEST_ASSERT_EQUAL_UINT32(i, q.front()->id);
      q.pop();
    }
    while (q.front()) q.pop();
  }
}

void test_waits_for_half_a_buffer() {
  static Player p;
  char line[32];
  p.command("R");
  for (int i = 0; i < Queue::SIZE / 2; i++) {
    TEST_ASSERT_NULL(p.due(5000));
    snprintf(line, sizeof(line), "F%d,100#00", i * 1000);
    p.command(line);
  }
  TEST_ASSERT_NOT_NULL(p.due(5000));
}

void test_keeps_the_timing_of_the_log() {
  static Player p;
  p.command("R");
  p.command("F0,100#01");
  p.command("F1500,101#02");
  p.command("F1500,102#03");
  p.command("E");
  const uint64_t t0 = 7000000;
  TEST_ASSERT_EQUAL_HEX32(0x100, p.due(t0)->id);
  p.sent(t0);
  TEST_ASSERT_NULL(p.due(t0 + 1499));
  TEST_ASSERT_EQUAL_HEX32(0x101, p.due(t0 + 1500)->id);
  p.sent(t0 + 1500);
  TEST_ASSERT_FALSE(p.finished());
  TEST_ASSERT_EQUAL_HEX32(0x102, p.due(t0 + 1700)->id);
  p.sent(t0 + 1700);
  TEST_ASSERT_TRUE(p.finished());
  TEST_ASSERT_FALSE(p.finished());       // only once
  TEST_ASSERT_EQUAL_UINT32(3, p.sent_count());
  TEST_ASSERT_EQUAL_UINT32(200, p.max_late_us());
  TEST_ASSERT_EQUAL_UINT32(66, p.avg_late_us());
}

void test_a_late_frame_does_not_shift_the_rest() {
  static Player p;
  p.command("R");
  p.command("F0,100#");
  p.command("F1000,100#");
  p.command("F9000,100#");
  p.command("E");
  p.due(0);
  p.sent(0);
  p.due(4000);
  p.sent(4000);                          // 3 ms late
  TEST_ASSERT_NULL(p.due(8999));
  TEST_ASSERT_NOT_NULL(p.due(9000));     // still on the original time line
}

void test_bad_lines_are_counted() {
  static Player p;
  TEST_ASSERT_TRUE(p.command("F0,100#00") == Player::Reply::NONE);   // before R: ignored
  TEST_ASSERT_EQUAL_UINT32(0, p.done());
  p.command("R");
  TEST_ASSERT_TRUE(p.command("F0,100#0") == Player::Reply::BAD);
  TEST_ASSERT_TRUE(p.command("hello") == Player::Reply::BAD);
  p.command("E");
  TEST_ASSERT_EQUAL_UINT32(2, p.done());
  TEST_ASSERT_TRUE(p.finished());
}

void test_restart_clears_everything() {
  static Player p;
  p.command("R");
  p.command("F0,100#00");
  p.command("bad");
  TEST_ASSERT_TRUE(p.command("R") == Player::Reply::READY);
  TEST_ASSERT_EQUAL_UINT32(0, p.done());
  p.command("E");
  TEST_ASSERT_NULL(p.due(0));
}

void test_line_reader() {
  LineReader r;
  const char *line = nullptr;
  for (const char *s = "E\r\n"; *s; s++) line = r.feed(*s);
  TEST_ASSERT_EQUAL_STRING("E", line);
  TEST_ASSERT_NULL(r.feed('\n'));
  for (int i = 0; i < 100; i++) r.feed('A');
  TEST_ASSERT_EQUAL_STRING("?", r.feed('\n'));
  r.feed('R');
  TEST_ASSERT_EQUAL_STRING("R", r.feed('\n'));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_standard_frame);
  RUN_TEST(test_parse_extended_and_empty);
  RUN_TEST(test_parse_rejects_garbage);
  RUN_TEST(test_queue_wraps_and_fills);
  RUN_TEST(test_waits_for_half_a_buffer);
  RUN_TEST(test_keeps_the_timing_of_the_log);
  RUN_TEST(test_a_late_frame_does_not_shift_the_rest);
  RUN_TEST(test_bad_lines_are_counted);
  RUN_TEST(test_restart_clears_everything);
  RUN_TEST(test_line_reader);
  return UNITY_END();
}
