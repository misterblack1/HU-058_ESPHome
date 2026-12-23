#include "protocol.h"

#define HU058_CMD_HDR0 0xAAU
#define HU058_CMD_HDR1 0x55U

#define HU058_STATUS_HDR0 0x55U
#define HU058_STATUS_HDR1 0xAAU

enum {
  RX_WAIT_HDR0 = 0,
  RX_WAIT_HDR1 = 1,
  RX_COLLECT = 2
};

uint8_t hu058_crc8(const uint8_t *data, uint8_t len) {
  uint8_t crc = 0x00U;
  uint8_t i;
  uint8_t bit;

  for (i = 0; i < len; i++) {
    crc ^= data[i];
    for (bit = 0; bit < 8; bit++) {
      if (crc & 0x01U) {
        crc = (uint8_t)((crc >> 1) ^ 0x8CU);
      } else {
        crc = (uint8_t)(crc >> 1);
      }
    }
  }
  return crc;
}

void hu058_rx_init(Hu058RxParser *p) {
  p->state = RX_WAIT_HDR0;
  p->idx = 0;
}

static void decode_cmd_frame(const uint8_t *buf, Hu058Cmd *out) {
  uint8_t d;
  uint8_t c;
  uint8_t val;

  for (d = 0; d < 4; d++) {
    out->digits[d] = buf[3U + d];
  }
  out->annunciators = buf[7];
  out->brightness = (uint8_t)(buf[8] & 0x0FU);
  out->display_on = (uint8_t)((buf[8] >> 7) & 0x01U);

  for (d = 0; d < 4; d++) {
    for (c = 0; c < 3; c++) {
      val = buf[9U + (uint8_t)(d * 3U) + c];
      out->rgb[d][c] = (val > 7U) ? 7U : val;
    }
  }

  out->buzzer_pattern = (uint8_t)(buf[21] & 0x03U);
  out->buzzer_passive = (uint8_t)((buf[21] >> 2) & 0x01U);
  out->alarm_seq = buf[22];
}

uint8_t hu058_rx_push(Hu058RxParser *p, uint8_t byte, Hu058Cmd *out) {
  switch (p->state) {
    case RX_WAIT_HDR0:
      if (byte == HU058_CMD_HDR0) {
        p->buf[0] = byte;
        p->state = RX_WAIT_HDR1;
      }
      break;

    case RX_WAIT_HDR1:
      if (byte == HU058_CMD_HDR1) {
        p->buf[1] = byte;
        p->idx = 2;
        p->state = RX_COLLECT;
      } else if (byte != HU058_CMD_HDR0) {
        /* Consecutive 0xAA stays in RX_WAIT_HDR1 so 0xAA 0xAA 0x55 syncs. */
        p->state = RX_WAIT_HDR0;
      }
      break;

    case RX_COLLECT:
      if (p->idx == 2U && byte != HU058_CMD_TYPE) {
        if (byte == HU058_CMD_HDR0) {
          p->buf[0] = byte;
          p->state = RX_WAIT_HDR1;
        } else {
          p->state = RX_WAIT_HDR0;
        }
        p->idx = 0U;
        break;
      }
      p->buf[p->idx++] = byte;
      if (p->idx >= HU058_CMD_FRAME_LEN) {
        p->state = RX_WAIT_HDR0;
        p->idx = 0U;
        if (p->buf[2] == HU058_CMD_TYPE &&
            p->buf[HU058_CMD_FRAME_LEN - 1U] ==
                hu058_crc8(&p->buf[2], HU058_CMD_FRAME_LEN - 3U)) {
          decode_cmd_frame(p->buf, out);
          return 1U;
        }
      }
      break;

    default:
      p->state = RX_WAIT_HDR0;
      p->idx = 0;
      break;
  }
  return 0U;
}

void hu058_build_status_frame(uint8_t *out10, uint8_t buttons, uint8_t silenced_seq,
                              uint16_t ntc_adc, uint16_t ldr_adc) {
  out10[0] = HU058_STATUS_HDR0;
  out10[1] = HU058_STATUS_HDR1;
  out10[2] = HU058_STATUS_TYPE;
  out10[3] = buttons;
  out10[4] = silenced_seq;
  out10[5] = (uint8_t)(ntc_adc & 0xFFU);
  out10[6] = (uint8_t)((ntc_adc >> 8) & 0xFFU);
  out10[7] = (uint8_t)(ldr_adc & 0xFFU);
  out10[8] = (uint8_t)((ldr_adc >> 8) & 0xFFU);
  out10[HU058_STATUS_FRAME_LEN - 1U] = hu058_crc8(&out10[2], HU058_STATUS_FRAME_LEN - 3U);
}

void hu058_alarm_on_button_press(Hu058AlarmState *st) {
  if (st->active_alarm_seq != 0U) {
    st->silenced_seq = st->active_alarm_seq;
  }
}

uint8_t hu058_alarm_should_ring(const Hu058AlarmState *st, uint8_t buzzer_pattern) {
  if (buzzer_pattern == 0U || st->active_alarm_seq == 0U ||
      st->active_alarm_seq == st->silenced_seq) {
    return 0U;
  }
  return 1U;
}
