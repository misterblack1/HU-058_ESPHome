#pragma once

#include "esphome/core/component.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/uart/uart.h"

#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace esphome {
namespace hu058_uart_bridge {

static constexpr uint8_t HU058_CMD_FRAME_LEN = 24;
static constexpr uint8_t HU058_STATUS_FRAME_LEN = 10;

class Hu058UartBridge : public Component, public uart::UARTDevice {
 public:
#ifdef USE_TIME
  void set_time(time::RealTimeClock *rtc) { time_ = rtc; }
#endif
  void set_max_current(uint8_t is) {
    max_current_ = is > 15 ? 15 : is;
    dirty_ = true;
  }
  void set_ntc_beta(float beta) { ntc_beta_ = beta; }
  void set_ntc_r0(float r0) { ntc_r0_ = r0; }
  void set_alarm_timeout_ms(uint32_t timeout_ms) { alarm_timeout_ms_ = timeout_ms; }

  void set_twelve_hour(bool v) {
    twelve_hour_ = v;
    dirty_ = true;
  }
  void set_blink_colon(bool v) {
    blink_colon_ = v;
    dirty_ = true;
  }
  void set_online(bool v) {
    online_ = v;
    dirty_ = true;
  }

  // Called by Hu058BridgeLight. Color components and brightness are 0..1 linear
  // values from ESPHome when gamma_correct is set to 1.0 in YAML.
  void set_light(bool on, float r, float g, float b, float brightness);

  void set_digit_color(int digit, float r, float g, float b);
  void clear_digit_colors();
  void lamp_test(uint32_t duration_ms);

  void set_alarm_enabled(bool enabled);
  void set_alarm_hour(int hour);
  void set_alarm_minute(int minute);
  void set_alarm_ringing(bool ringing);
  void set_buzzer_passive(bool passive);

#ifdef USE_BINARY_SENSOR
  void register_button1(binary_sensor::BinarySensor *btn) { button1_ = btn; }
  void register_button2(binary_sensor::BinarySensor *btn) { button2_ = btn; }
#endif
#ifdef USE_SENSOR
  void register_temperature_sensor(sensor::Sensor *sens) { temperature_sensor_ = sens; }
  void register_light_sensor(sensor::Sensor *sens) { light_sensor_ = sens; }
#endif
  void add_alarm_ringing_callback(std::function<void(bool)> cb) {
    alarm_ringing_callbacks_.push_back(std::move(cb));
  }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

 protected:
  enum RxState : uint8_t {
    RX_WAIT_HDR0 = 0,
    RX_WAIT_HDR1 = 1,
    RX_COLLECT = 2,
  };

  void handle_rx_byte_(uint8_t byte);
  void process_status_frame_(const uint8_t *frame);
  void build_cmd_frame_(uint8_t *out, bool valid_time, int hour, int minute, bool colon);
  void start_alarm_(uint32_t now_ms, bool manual, bool notify);
  void stop_alarm_(bool notify);
  uint8_t allocate_alarm_seq_();
  void notify_alarm_ringing_(bool ringing);

  static uint8_t crc8_maxim_(const uint8_t *data, uint8_t len);
  static uint8_t current_for_(float brightness);
  static uint8_t duty_level_3bit_(float c);
  static float ntc_adc_to_celsius_(uint16_t adc, float r0, float beta);
  static float ldr_adc_to_percent_(uint16_t adc);

#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  binary_sensor::BinarySensor *button1_{nullptr};
  binary_sensor::BinarySensor *button2_{nullptr};
#endif
#ifdef USE_SENSOR
  sensor::Sensor *temperature_sensor_{nullptr};
  sensor::Sensor *light_sensor_{nullptr};
#endif

  std::vector<std::function<void(bool)>> alarm_ringing_callbacks_;

  uint8_t max_current_{15};
  bool twelve_hour_{true};
  bool blink_colon_{true};
  bool online_{false};
  float ntc_beta_{3950.0f};
  float ntc_r0_{10000.0f};
  uint32_t alarm_timeout_ms_{300000UL};

  bool enabled_{false};
  float base_rgb_[3]{1.0f, 1.0f, 1.0f};
  float digit_rgb_[4][3]{};
  bool digit_set_[4]{};
  uint8_t requested_current_{15};

  bool lamp_active_{false};
  uint32_t lamp_until_ms_{0};

  bool alarm_enabled_{false};
  int alarm_hour_{7};
  int alarm_minute_{0};
  bool alarm_ringing_{false};
  bool alarm_manual_{false};
  bool buzzer_passive_{false};
  uint8_t alarm_seq_{0};
  uint8_t next_alarm_seq_{1};
  uint32_t alarm_started_ms_{0};
  int last_triggered_hhmm_{-1};
  uint32_t last_alarm_check_ms_{0};

  bool have_rx_buttons_{false};
  uint8_t last_buttons_{0};
  RxState rx_state_{RX_WAIT_HDR0};
  uint8_t rx_idx_{0};
  uint8_t rx_buf_[HU058_STATUS_FRAME_LEN]{};
  uint8_t tx_frame_[HU058_CMD_FRAME_LEN]{};

  bool last_valid_{false};
  int last_key_{-1};
  bool last_colon_{false};
  bool dirty_{true};
  bool urgent_tx_{true};
  uint32_t last_tx_ms_{0};
};

class Hu058BridgeLight : public light::LightOutput {
 public:
  void set_bridge(Hu058UartBridge *bridge) { bridge_ = bridge; }

  light::LightTraits get_traits() override {
    auto traits = light::LightTraits();
    traits.set_supported_color_modes({light::ColorMode::RGB});
    return traits;
  }

  void write_state(light::LightState *state) override {
    if (bridge_ == nullptr)
      return;
    auto v = state->current_values;
    float bright;
    state->current_values_as_brightness(&bright);
    bridge_->set_light(v.is_on(), v.get_red(), v.get_green(), v.get_blue(), bright);
  }

 protected:
  Hu058UartBridge *bridge_{nullptr};
};

}  // namespace hu058_uart_bridge
}  // namespace esphome
