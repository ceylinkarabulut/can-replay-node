// ESP32 + SN65HVD230: receives a CAN log over USB serial (tools/replay.py) and sends the frames on
// the bus with their original timing.
#include <Arduino.h>
#include <driver/twai.h>
#include <esp_timer.h>

#include "replay.h"

static const gpio_num_t PIN_CAN_TX = GPIO_NUM_21;   // to CTX / D on the transceiver
static const gpio_num_t PIN_CAN_RX = GPIO_NUM_22;   // to CRX / R on the transceiver
static const uint32_t   SERIAL_BAUD = 921600;
static const uint32_t   CREDIT_EVERY = 32;          // report progress every this many frames

static replay::Player player;
static replay::LineReader reader;
static uint32_t reported = 0;

static void can_begin() {
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(PIN_CAN_TX, PIN_CAN_RX, TWAI_MODE_NORMAL);
  g.tx_queue_len = 8;    // short on purpose: a frame waiting here is already counted as sent
  twai_timing_config_t t = TWAI_TIMING_CONFIG_500KBITS();
  twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &t, &f) != ESP_OK || twai_start() != ESP_OK) {
    Serial.println("ERR CAN driver did not start");
    while (true) delay(1000);
  }
}

// Goes bus-off when the bus is shorted, has no termination or the wrong bitrate.
static void can_recover() {
  twai_status_info_t s;
  if (twai_get_status_info(&s) != ESP_OK) return;
  if (s.state == TWAI_STATE_BUS_OFF) {
    Serial.println("ERR bus-off, check wiring, termination and bitrate");
    twai_initiate_recovery();
  } else if (s.state == TWAI_STATE_STOPPED) {
    twai_start();
  }
}

// Also repeats the last count once per second, so the PC can tell a quiet part of the log from a
// node that stopped working.
static void report_progress(bool force) {
  static uint32_t last_ms = 0;
  uint32_t n = player.done();
  uint32_t news = n - reported;
  bool quiet = millis() - last_ms >= 1000;
  if (news < CREDIT_EVERY && !(force && news) && !quiet) return;
  reported = n;
  last_ms = millis();
  Serial.printf("C%lu\n", (unsigned long)n);
}

void setup() {
  Serial.setRxBufferSize(8192);
  Serial.begin(SERIAL_BAUD);
  can_begin();
}

void loop() {
  for (int n = Serial.available(); n > 0; n--) {
    const char *line = reader.feed((char)Serial.read());
    if (line && player.command(line) == replay::Player::Reply::READY) {
      twai_clear_transmit_queue();
      reported = 0;
      Serial.printf("READY %u\n", (unsigned)replay::Queue::SIZE);
    }
  }

  while (const replay::Frame *f = player.due((uint64_t)esp_timer_get_time())) {
    twai_message_t m = {};
    m.identifier = f->id;
    m.extd = f->extended;
    m.data_length_code = f->dlc;
    memcpy(m.data, f->data, f->dlc);
    if (twai_transmit(&m, 0) != ESP_OK) break;   // bus busy or down, try the same frame again
    player.sent((uint64_t)esp_timer_get_time());
  }

  twai_message_t rx;
  while (twai_receive(&rx, 0) == ESP_OK) {}      // not used, but the queue must not fill up

  static uint32_t last_check = 0;
  if (millis() - last_check >= 100) {
    last_check = millis();
    can_recover();
    report_progress(true);
  } else {
    report_progress(false);
  }

  if (player.finished()) {
    report_progress(true);
    Serial.printf("DONE sent=%lu bad=%lu max_late_us=%lu avg_late_us=%lu\n",
                  (unsigned long)player.sent_count(), (unsigned long)player.bad_count(),
                  (unsigned long)player.max_late_us(), (unsigned long)player.avg_late_us());
  }
}
