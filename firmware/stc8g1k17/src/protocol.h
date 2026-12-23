#ifndef HU058_PROTOCOL_H
#define HU058_PROTOCOL_H

#include <stdint.h>

#define HU058_CMD_FRAME_LEN 24
#define HU058_STATUS_FRAME_LEN 10
#define HU058_CMD_TYPE 0x01U
#define HU058_STATUS_TYPE 0x02U

typedef struct {
  uint8_t digits[4];
  uint8_t annunciators;
  uint8_t brightness;
  uint8_t display_on;
  uint8_t rgb[4][3];
  uint8_t buzzer_pattern;
  uint8_t buzzer_passive;
  uint8_t alarm_seq;
} Hu058Cmd;

typedef struct {
  uint8_t state;
  uint8_t idx;
  uint8_t buf[HU058_CMD_FRAME_LEN];
} Hu058RxParser;

typedef struct {
  uint8_t active_alarm_seq;
  uint8_t silenced_seq;
} Hu058AlarmState;

uint8_t hu058_crc8(const uint8_t *data, uint8_t len);
void hu058_rx_init(Hu058RxParser *p);
uint8_t hu058_rx_push(Hu058RxParser *p, uint8_t byte, Hu058Cmd *out);
void hu058_build_status_frame(uint8_t *out10, uint8_t buttons, uint8_t silenced_seq,
                              uint16_t ntc_adc, uint16_t ldr_adc);
void hu058_alarm_on_button_press(Hu058AlarmState *st);
uint8_t hu058_alarm_should_ring(const Hu058AlarmState *st, uint8_t buzzer_pattern);

#endif
