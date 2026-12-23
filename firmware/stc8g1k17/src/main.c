#include <stdint.h>
#include "display_map.h"
#include "hw_io.h"
#include "protocol.h"
#include "stc8g.h"

#define BTN_POLL_MS       10UL
#define BTN_DEBOUNCE_TICKS 3U /* 3 * 10 ms = 30 ms stability window */
#define ADC_POLL_MS       50UL
#define BUZZER_POLL_MS    10UL
#define STATUS_PERIOD_MS  2000UL
#define RX_WATCHDOG_MS    10000UL
#define ALARM_CYCLE_MS    1200U /* 200 ON, 150 OFF, 200 ON, 650 OFF */

static HU058_XDATA Hu058RxParser g_rx_parser;
static HU058_XDATA Hu058Cmd g_cmd;
static HU058_XDATA ScanSchedule g_sched_tmp;
static HU058_XDATA uint8_t g_tx_frame[HU058_STATUS_FRAME_LEN];
static HU058_XDATA uint16_t g_ntc_samples[8];
static HU058_XDATA uint16_t g_ldr_samples[8];

static Hu058AlarmState g_alarm;

static void init_boot_default_cmd(void) {
  uint8_t d;

  for (d = 0U; d < 4U; d++) {
    g_cmd.digits[d] = (uint8_t)'-';
    g_cmd.rgb[d][0] = 7U;
    g_cmd.rgb[d][1] = 3U;
    g_cmd.rgb[d][2] = 0U;
  }
  g_cmd.annunciators = 0U;
  g_cmd.brightness = 5U;
  g_cmd.display_on = 1U;
  g_cmd.buzzer_pattern = 0U;
  g_cmd.buzzer_passive = 0U;
  g_cmd.alarm_seq = 0U;
}

static uint8_t send_status(uint8_t buttons, uint16_t ntc_avg, uint16_t ldr_avg) {
  hu058_build_status_frame(g_tx_frame, buttons, g_alarm.silenced_seq, ntc_avg, ldr_avg);
  return hw_uart_send_buf(g_tx_frame, HU058_STATUS_FRAME_LEN);
}

void main(void) {
  uint8_t rx_byte;
  uint8_t btn_last_raw = 0U;
  uint8_t btn_stable = 0U;
  uint8_t btn_stable_cnt = 0U;
  uint8_t adc_idx = 0U;
  uint8_t adc_count = 0U;
  uint16_t ntc_sum = 0U;
  uint16_t ldr_sum = 0U;
  uint16_t ntc_avg = 0U;
  uint16_t ldr_avg = 0U;
  uint16_t ntc_raw;
  uint16_t ldr_raw;
  uint8_t have_rx = 0U;
  uint8_t status_pending = 0U;
  uint8_t was_ringing = 0U;
  uint16_t cadence_ms = 0U;
  uint32_t now;
  uint32_t last_rx_ms = 0UL;
  uint32_t last_btn_ms = 0UL;
  uint32_t last_adc_ms = 0UL;
  uint32_t last_buzzer_ms = 0UL;
  uint32_t last_status_ms = 0UL;

  g_alarm.active_alarm_seq = 0U;
  g_alarm.silenced_seq = 0U;
  hu058_rx_init(&g_rx_parser);
  init_boot_default_cmd();
  hu058_render_schedule(&g_cmd, &g_sched_tmp);

  hw_init();
  hw_set_buzzer(0U, 0U);
  hw_set_schedule(&g_sched_tmp);

  now = hw_millis();
  last_btn_ms = now;
  last_adc_ms = now;
  last_buzzer_ms = now;
  last_status_ms = now;

  for (;;) {
    hw_service_display();
    now = hw_millis();

    /* Process incoming UART bytes into command frames */
    while (hw_uart_read_byte(&rx_byte)) {
      hw_service_display();
      if (hu058_rx_push(&g_rx_parser, rx_byte, &g_cmd)) {
        g_alarm.active_alarm_seq = g_cmd.alarm_seq;
        hu058_render_schedule(&g_cmd, &g_sched_tmp);
        hw_set_schedule(&g_sched_tmp);
        last_rx_ms = now;
        have_rx = 1U;
        if (!hu058_alarm_should_ring(&g_alarm, g_cmd.buzzer_pattern)) {
          was_ringing = 0U;
          cadence_ms = 0U;
          hw_set_buzzer(0U, 0U);
        }
      }
    }

    /* Debounce S1/S2 every 10 ms (30 ms stability) */
    if ((uint32_t)(now - last_btn_ms) >= BTN_POLL_MS) {
      uint8_t raw;

      last_btn_ms = now;
      raw = hw_read_buttons();
      if (raw == btn_last_raw) {
        if (btn_stable_cnt < BTN_DEBOUNCE_TICKS) {
          btn_stable_cnt++;
        }
        if (btn_stable_cnt >= BTN_DEBOUNCE_TICKS && raw != btn_stable) {
          uint8_t pressed_edges = (uint8_t)(raw & (uint8_t)(~btn_stable));
          btn_stable = raw;
          if (pressed_edges != 0U) {
            hu058_alarm_on_button_press(&g_alarm);
            if (!hu058_alarm_should_ring(&g_alarm, g_cmd.buzzer_pattern)) {
              was_ringing = 0U;
              cadence_ms = 0U;
              hw_set_buzzer(0U, 0U);
            }
          }
          status_pending = 1U;
        }
      } else {
        btn_last_raw = raw;
        btn_stable_cnt = 0U;
      }
    }

    /* Sample ADC6 (NTC) and ADC7 (LDR) every 50 ms into 8-sample rolling averages */
    if ((uint32_t)(now - last_adc_ms) >= ADC_POLL_MS) {
      last_adc_ms = now;
      ntc_raw = hw_adc_read(HU058_ADC_CH_NTC);
      ldr_raw = hw_adc_read(HU058_ADC_CH_LDR);

      if (adc_count < 8U) {
        g_ntc_samples[adc_idx] = ntc_raw;
        g_ldr_samples[adc_idx] = ldr_raw;
        ntc_sum = (uint16_t)(ntc_sum + ntc_raw);
        ldr_sum = (uint16_t)(ldr_sum + ldr_raw);
        adc_count++;
        ntc_avg = (uint16_t)(ntc_sum / adc_count);
        ldr_avg = (uint16_t)(ldr_sum / adc_count);
      } else {
        ntc_sum = (uint16_t)(ntc_sum - g_ntc_samples[adc_idx] + ntc_raw);
        ldr_sum = (uint16_t)(ldr_sum - g_ldr_samples[adc_idx] + ldr_raw);
        g_ntc_samples[adc_idx] = ntc_raw;
        g_ldr_samples[adc_idx] = ldr_raw;
        ntc_avg = (uint16_t)(ntc_sum >> 3);
        ldr_avg = (uint16_t)(ldr_sum >> 3);
      }
      adc_idx = (uint8_t)((adc_idx + 1U) & 0x07U);
    }

    /* Update buzzer cadence every 10 ms with 10 s UART watchdog */
    if ((uint32_t)(now - last_buzzer_ms) >= BUZZER_POLL_MS) {
      uint8_t active = 0U;

      last_buzzer_ms = now;
      if (have_rx && ((uint32_t)(now - last_rx_ms) > RX_WATCHDOG_MS)) {
        /* Clear have_rx on timeout so 49.7-day uint32_t wrap cannot re-arm it */
        have_rx = 0U;
      }
      if (have_rx && hu058_alarm_should_ring(&g_alarm, g_cmd.buzzer_pattern)) {
        if (!was_ringing) {
          was_ringing = 1U;
          cadence_ms = 0U;
        }
        if (g_cmd.buzzer_pattern == 1U) {
          /* 200 ms ON, 150 ms OFF, 200 ms ON, 650 ms OFF */
          if (cadence_ms < 200U || (cadence_ms >= 350U && cadence_ms < 550U)) {
            active = 1U;
          }
          cadence_ms = (uint16_t)(cadence_ms + (uint16_t)BUZZER_POLL_MS);
          if (cadence_ms >= ALARM_CYCLE_MS) {
            cadence_ms = 0U;
          }
        } else if (g_cmd.buzzer_pattern == 2U) {
          active = 1U;
        }
        hw_set_buzzer(active, g_cmd.buzzer_passive);
      } else {
        was_ringing = 0U;
        cadence_ms = 0U;
        hw_set_buzzer(0U, 0U);
      }
    }

    /* Periodic 2000 ms status heartbeat */
    if ((uint32_t)(now - last_status_ms) >= STATUS_PERIOD_MS) {
      status_pending = 1U;
    }

    /* Flush pending status frame atomically (retries if TX ring is temporarily full) */
    if (status_pending) {
      if (send_status(btn_stable, ntc_avg, ldr_avg)) {
        status_pending = 0U;
        last_status_ms = now;
      }
    }
  }
}
