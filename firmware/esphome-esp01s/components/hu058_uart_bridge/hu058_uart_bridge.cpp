#include "hu058_uart_bridge.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <cmath>

namespace esphome {
namespace hu058_uart_bridge {

static const char *const TAG = "hu058_uart_bridge";

static constexpr uint8_t CMD_HDR0 = 0xAA;
static constexpr uint8_t CMD_HDR1 = 0x55;
static constexpr uint8_t CMD_TYPE = 0x01;

static constexpr uint8_t STATUS_HDR0 = 0x55;
static constexpr uint8_t STATUS_HDR1 = 0xAA;
static constexpr uint8_t STATUS_TYPE = 0x02;

static constexpr uint8_t ANNUN_COLON_UP = 0x01;
static constexpr uint8_t ANNUN_COLON_LO = 0x02;
static constexpr uint8_t ANNUN_AM = 0x04;
static constexpr uint8_t ANNUN_ALL = 0x1F;

static constexpr uint32_t TX_HEARTBEAT_MS = 2000UL;
static constexpr uint32_t TX_MIN_INTERVAL_MS = 30UL;
static constexpr uint32_t ALARM_CHECK_MS = 1000UL;
static constexpr uint8_t RX_MAX_BYTES_PER_LOOP = 64;

static constexpr float PANEL_GAMMA = 2.8f;
static constexpr float LAMP_BRIGHTNESS = 0.5f;
static constexpr float R_PULLUP_OHMS = 10000.0f;
static constexpr float NTC_T0_KELVIN = 298.15f;

// AiP33628 current step to mA (tenths of a mA), matching aip33628.h.
static const uint16_t IS_MA[16] = {25,  51,  76,  101, 126, 152, 177, 202,
                                   227, 253, 278, 303, 328, 354, 379, 404};

static inline float clamp_f(float v, float lo, float hi) {
  if (!std::isfinite(v))
    return lo;
  if (v < lo)
    return lo;
  if (v > hi)
    return hi;
  return v;
}

static inline uint32_t clamp_lamp_duration(uint32_t ms) {
  if (ms < 100UL)
    return 100UL;
  if (ms > 600000UL)
    return 600000UL;
  return ms;
}

uint8_t Hu058UartBridge::crc8_maxim_(const uint8_t *data, uint8_t len) {
  uint8_t crc = 0x00;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 0x01) {
        crc = static_cast<uint8_t>((crc >> 1) ^ 0x8C);
      } else {
        crc = static_cast<uint8_t>(crc >> 1);
      }
    }
  }
  return crc;
}

// Perceived brightness curve matching aip33628.cpp, accounting for the 2.5 mA floor.
uint8_t Hu058UartBridge::current_for_(float brightness) {
  const float p_min = powf(static_cast<float>(IS_MA[0]) / static_cast<float>(IS_MA[15]),
                           1.0f / PANEL_GAMMA);
  const float p = p_min + clamp_f(brightness, 0.0f, 1.0f) * (1.0f - p_min);
  const float want = powf(p, PANEL_GAMMA) * static_cast<float>(IS_MA[15]);
  uint8_t best = 0;
  for (uint8_t i = 1; i < 16; i++) {
    if (fabsf(static_cast<float>(IS_MA[i]) - want) <
        fabsf(static_cast<float>(IS_MA[best]) - want)) {
      best = i;
    }
  }
  return best;
}

// Gamma-linearized 3-bit BAM duty (0..7) for the STC8G1K17 co-processor.
uint8_t Hu058UartBridge::duty_level_3bit_(float c) {
  return static_cast<uint8_t>(lroundf(powf(clamp_f(c, 0.0f, 1.0f), PANEL_GAMMA) * 7.0f));
}

float Hu058UartBridge::ntc_adc_to_celsius_(uint16_t adc, float r0, float beta) {
  if (adc == 0 || adc >= 1023 || r0 <= 0.0f || beta <= 0.0f)
    return NAN;
  const float r_ntc =
      R_PULLUP_OHMS * static_cast<float>(adc) / (1023.0f - static_cast<float>(adc));
  const float inv_t = (1.0f / NTC_T0_KELVIN) + (logf(r_ntc / r0) / beta);
  return (1.0f / inv_t) - 273.15f;
}

float Hu058UartBridge::ldr_adc_to_percent_(uint16_t adc) {
  const float pct = 100.0f * (1023.0f - static_cast<float>(adc)) / 1023.0f;
  return clamp_f(pct, 0.0f, 100.0f);
}

void Hu058UartBridge::setup() {
  const uint32_t now_ms = millis();
  last_alarm_check_ms_ = now_ms;
  last_tx_ms_ = now_ms;
  dirty_ = true;
  urgent_tx_ = true;
}

void Hu058UartBridge::dump_config() {
  ESP_LOGCONFIG(TAG, "HU-058 UART Bridge:");
  this->check_uart_settings(9600);
  ESP_LOGCONFIG(TAG, "  Max current: IS 0x%X", max_current_);
  ESP_LOGCONFIG(TAG, "  Hour format: %s", twelve_hour_ ? "12 hour" : "24 hour");
  ESP_LOGCONFIG(TAG, "  Colon: %s", blink_colon_ ? "blinking" : "steady");
  ESP_LOGCONFIG(TAG, "  NTC: R0=%.0f ohm, Beta=%.0f K", ntc_r0_, ntc_beta_);
  ESP_LOGCONFIG(TAG, "  Alarm timeout: %u ms", static_cast<unsigned>(alarm_timeout_ms_));
}

void Hu058UartBridge::set_light(bool on, float r, float g, float b, float brightness) {
  enabled_ = on && brightness > 0.0f;

  // Picking a new master color clears per-digit overrides; brightness-only changes keep them.
  const bool color_moved = fabsf(r - base_rgb_[0]) > 0.002f ||
                           fabsf(g - base_rgb_[1]) > 0.002f ||
                           fabsf(b - base_rgb_[2]) > 0.002f;
  if (color_moved) {
    clear_digit_colors();
  }

  base_rgb_[0] = clamp_f(r, 0.0f, 1.0f);
  base_rgb_[1] = clamp_f(g, 0.0f, 1.0f);
  base_rgb_[2] = clamp_f(b, 0.0f, 1.0f);
  requested_current_ = current_for_(brightness);
  dirty_ = true;
}

void Hu058UartBridge::set_digit_color(int digit, float r, float g, float b) {
  if (digit < -1 || digit > 3)
    return;
  for (int blk = 0; blk < 4; blk++) {
    if (digit != -1 && digit != blk)
      continue;
    digit_rgb_[blk][0] = clamp_f(r, 0.0f, 1.0f);
    digit_rgb_[blk][1] = clamp_f(g, 0.0f, 1.0f);
    digit_rgb_[blk][2] = clamp_f(b, 0.0f, 1.0f);
    digit_set_[blk] = true;
  }
  dirty_ = true;
}

void Hu058UartBridge::clear_digit_colors() {
  for (bool &v : digit_set_) {
    v = false;
  }
  dirty_ = true;
}

void Hu058UartBridge::lamp_test(uint32_t duration_ms) {
  lamp_active_ = true;
  lamp_until_ms_ = millis() + clamp_lamp_duration(duration_ms);
  dirty_ = true;
}

void Hu058UartBridge::set_alarm_enabled(bool enabled) {
  alarm_enabled_ = enabled;
  if (!enabled && alarm_ringing_ && !alarm_manual_) {
    stop_alarm_(true);
  }
}

void Hu058UartBridge::set_alarm_hour(int hour) {
  if (hour < 0)
    hour = 0;
  if (hour > 23)
    hour = 23;
  alarm_hour_ = hour;
}

void Hu058UartBridge::set_alarm_minute(int minute) {
  if (minute < 0)
    minute = 0;
  if (minute > 59)
    minute = 59;
  alarm_minute_ = minute;
}

void Hu058UartBridge::set_alarm_ringing(bool ringing) {
  if (ringing == alarm_ringing_)
    return;
  if (ringing) {
    start_alarm_(millis(), true, false);
  } else {
    stop_alarm_(false);
  }
}

void Hu058UartBridge::set_buzzer_passive(bool passive) {
  buzzer_passive_ = passive;
  dirty_ = true;
  urgent_tx_ = true;
}

uint8_t Hu058UartBridge::allocate_alarm_seq_() {
  const uint8_t seq = next_alarm_seq_;
  next_alarm_seq_ = (next_alarm_seq_ >= 255) ? 1 : static_cast<uint8_t>(next_alarm_seq_ + 1);
  return seq;
}

void Hu058UartBridge::notify_alarm_ringing_(bool ringing) {
  for (auto &cb : alarm_ringing_callbacks_) {
    if (cb)
      cb(ringing);
  }
}

void Hu058UartBridge::start_alarm_(uint32_t now_ms, bool manual, bool notify) {
  alarm_ringing_ = true;
  alarm_manual_ = manual;
  alarm_seq_ = allocate_alarm_seq_();
  alarm_started_ms_ = now_ms;
  dirty_ = true;
  urgent_tx_ = true;
  if (notify) {
    notify_alarm_ringing_(true);
  }
}

void Hu058UartBridge::stop_alarm_(bool notify) {
  const bool was_ringing = alarm_ringing_;
  alarm_ringing_ = false;
  alarm_manual_ = false;
  alarm_seq_ = 0;
  dirty_ = true;
  urgent_tx_ = true;
  if (notify && was_ringing) {
    notify_alarm_ringing_(false);
  }
}

void Hu058UartBridge::handle_rx_byte_(uint8_t byte) {
  switch (rx_state_) {
    case RX_WAIT_HDR0:
      if (byte == STATUS_HDR0) {
        rx_buf_[0] = byte;
        rx_state_ = RX_WAIT_HDR1;
      }
      break;

    case RX_WAIT_HDR1:
      if (byte == STATUS_HDR1) {
        rx_buf_[1] = byte;
        rx_idx_ = 2;
        rx_state_ = RX_COLLECT;
      } else if (byte != STATUS_HDR0) {
        // Stay in RX_WAIT_HDR1 on repeated 0x55 so 0x55 0x55 0xAA syncs cleanly.
        rx_state_ = RX_WAIT_HDR0;
      }
      break;

    case RX_COLLECT:
      if (rx_idx_ == 2 && byte != STATUS_TYPE) {
        if (byte == STATUS_HDR0) {
          rx_buf_[0] = byte;
          rx_state_ = RX_WAIT_HDR1;
        } else {
          rx_state_ = RX_WAIT_HDR0;
        }
        rx_idx_ = 0;
        break;
      }
      rx_buf_[rx_idx_++] = byte;
      if (rx_idx_ >= HU058_STATUS_FRAME_LEN) {
        rx_state_ = RX_WAIT_HDR0;
        rx_idx_ = 0;
        if (rx_buf_[2] == STATUS_TYPE &&
            rx_buf_[9] == crc8_maxim_(&rx_buf_[2], 7)) {
          process_status_frame_(rx_buf_);
        }
      }
      break;

    default:
      rx_state_ = RX_WAIT_HDR0;
      rx_idx_ = 0;
      break;
  }
}

void Hu058UartBridge::process_status_frame_(const uint8_t *frame) {
  const uint8_t buttons = frame[3];
  const uint8_t silenced_seq = frame[4];

  if (alarm_ringing_ && alarm_seq_ != 0 && silenced_seq == alarm_seq_) {
    stop_alarm_(true);
  } else if (!alarm_ringing_ && silenced_seq != 0 && silenced_seq == next_alarm_seq_) {
    // Avoid colliding with a stale silenced_seq kept by the 8051 across an ESP reboot.
    next_alarm_seq_ = (next_alarm_seq_ >= 255) ? 1 : static_cast<uint8_t>(next_alarm_seq_ + 1);
  }

#ifdef USE_BINARY_SENSOR
  if (!have_rx_buttons_ || ((buttons ^ last_buttons_) & 0x01)) {
    if (button1_ != nullptr)
      button1_->publish_state((buttons & 0x01) != 0);
  }
  if (!have_rx_buttons_ || ((buttons ^ last_buttons_) & 0x02)) {
    if (button2_ != nullptr)
      button2_->publish_state((buttons & 0x02) != 0);
  }
#endif
  have_rx_buttons_ = true;
  last_buttons_ = buttons;

#ifdef USE_SENSOR
  const uint16_t ntc_adc =
      static_cast<uint16_t>(frame[5]) | (static_cast<uint16_t>(frame[6]) << 8);
  const uint16_t ldr_adc =
      static_cast<uint16_t>(frame[7]) | (static_cast<uint16_t>(frame[8]) << 8);
  if (temperature_sensor_ != nullptr) {
    temperature_sensor_->publish_state(ntc_adc_to_celsius_(ntc_adc, ntc_r0_, ntc_beta_));
  }
  if (light_sensor_ != nullptr) {
    light_sensor_->publish_state(ldr_adc_to_percent_(ldr_adc));
  }
#endif
}

void Hu058UartBridge::build_cmd_frame_(uint8_t *out, bool valid_time, int hour, int minute,
                                       bool colon) {
  out[0] = CMD_HDR0;
  out[1] = CMD_HDR1;
  out[2] = CMD_TYPE;

  uint8_t want_is = requested_current_;
  uint8_t display_on = enabled_ ? 1 : 0;
  uint8_t annunciators = 0;

  if (lamp_active_) {
    for (int d = 0; d < 4; d++) {
      out[3 + d] = '8';
      out[9 + d * 3 + 0] = 7;
      out[9 + d * 3 + 1] = 7;
      out[9 + d * 3 + 2] = 7;
    }
    annunciators = ANNUN_ALL;
    want_is = current_for_(LAMP_BRIGHTNESS);
    display_on = 1;
  } else {
    if (!enabled_) {
      for (int d = 0; d < 4; d++) {
        out[3 + d] = ' ';
      }
    } else if (!valid_time) {
      for (int d = 0; d < 4; d++) {
        out[3 + d] = '-';
      }
    } else {
      const bool pm = hour >= 12;
      int disp_hour = hour;
      if (twelve_hour_) {
        disp_hour %= 12;
        if (disp_hour == 0)
          disp_hour = 12;
      }
      out[3] = (disp_hour >= 10) ? static_cast<uint8_t>('0' + disp_hour / 10) : ' ';
      out[4] = static_cast<uint8_t>('0' + disp_hour % 10);
      out[5] = static_cast<uint8_t>('0' + minute / 10);
      out[6] = static_cast<uint8_t>('0' + minute % 10);

      if (colon) {
        if (online_)
          annunciators |= ANNUN_COLON_UP;
        annunciators |= ANNUN_COLON_LO;
      }
      if (twelve_hour_ && !pm) {
        annunciators |= ANNUN_AM;
      }
    }

    for (int d = 0; d < 4; d++) {
      const float *c = digit_set_[d] ? digit_rgb_[d] : base_rgb_;
      out[9 + d * 3 + 0] = duty_level_3bit_(c[0]);
      out[9 + d * 3 + 1] = duty_level_3bit_(c[1]);
      out[9 + d * 3 + 2] = duty_level_3bit_(c[2]);
    }
  }

  const uint8_t is = want_is < max_current_ ? want_is : max_current_;
  out[7] = annunciators;
  out[8] = static_cast<uint8_t>((display_on ? 0x80 : 0x00) | (is & 0x0F));

  const uint8_t pattern = alarm_ringing_ ? 1 : 0;
  out[21] = static_cast<uint8_t>(pattern | (buzzer_passive_ ? 0x04 : 0x00));
  out[22] = alarm_ringing_ ? alarm_seq_ : 0;
  out[23] = crc8_maxim_(&out[2], 21);
}

void Hu058UartBridge::loop() {
  const uint32_t now_ms = millis();

  // Bounded drain keeps noisy UART lines from starving ESP8266 Wi-Fi tasks.
  uint8_t rx_count = 0;
  while (this->available() > 0 && rx_count < RX_MAX_BYTES_PER_LOOP) {
    uint8_t byte = 0;
    if (!this->read_byte(&byte))
      break;
    handle_rx_byte_(byte);
    rx_count++;
  }

  if (lamp_active_ && static_cast<int32_t>(now_ms - lamp_until_ms_) >= 0) {
    lamp_active_ = false;
    dirty_ = true;
  }

  if (alarm_ringing_ && alarm_timeout_ms_ > 0 &&
      static_cast<uint32_t>(now_ms - alarm_started_ms_) >= alarm_timeout_ms_) {
    stop_alarm_(true);
  }

  bool valid = false;
  int hour = 0;
  int minute = 0;
#ifdef USE_TIME
  if (time_ != nullptr) {
    const ESPTime now = time_->now();
    if (now.is_valid()) {
      valid = true;
      hour = now.hour;
      minute = now.minute;
    }
  }
#endif

  if (static_cast<uint32_t>(now_ms - last_alarm_check_ms_) >= ALARM_CHECK_MS) {
    last_alarm_check_ms_ = now_ms;
    if (valid) {
      const int hhmm = hour * 60 + minute;
      if (hhmm != last_triggered_hhmm_) {
        last_triggered_hhmm_ = -1;
      }
      if (alarm_enabled_ && hour == alarm_hour_ && minute == alarm_minute_ &&
          hhmm != last_triggered_hhmm_) {
        last_triggered_hhmm_ = hhmm;
        if (!alarm_ringing_) {
          start_alarm_(now_ms, false, true);
        }
      }
    }
  }

  const int key = valid ? (hour * 60 + minute) : -1;
  const bool colon = blink_colon_ ? (((now_ms / 1000UL) % 2UL) == 0UL) : true;
  const bool content_changed =
      dirty_ || valid != last_valid_ || key != last_key_ || colon != last_colon_;
  const uint32_t since_tx_ms = static_cast<uint32_t>(now_ms - last_tx_ms_);
  const bool heartbeat_due = since_tx_ms >= TX_HEARTBEAT_MS;
  const bool min_interval_met = since_tx_ms >= TX_MIN_INTERVAL_MS;

  if (!urgent_tx_ && !heartbeat_due && !(content_changed && min_interval_met)) {
    return;
  }

  last_valid_ = valid;
  last_key_ = key;
  last_colon_ = colon;
  dirty_ = false;
  urgent_tx_ = false;
  last_tx_ms_ = now_ms;

  build_cmd_frame_(tx_frame_, valid, hour, minute, colon);
  this->write_array(tx_frame_, HU058_CMD_FRAME_LEN);
}

}  // namespace hu058_uart_bridge
}  // namespace esphome
