#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/protocol.h"

static void build_test_cmd_frame(uint8_t *f, uint8_t alarm_seq, uint8_t buzzer_ctrl) {
  memset(f, 0, HU058_CMD_FRAME_LEN);
  f[0] = 0xAA; f[1] = 0x55; f[2] = 0x01;
  f[3] = '1'; f[4] = '2'; f[5] = '3'; f[6] = '4';
  f[7] = 0x03;        /* colon upper+lower */
  f[8] = 0x80 | 11;   /* display_on=1, brightness=11 */
  f[9] = 7; f[10] = 0; f[11] = 0; /* digit 0 red */
  f[21] = buzzer_ctrl;
  f[22] = alarm_seq;
  f[23] = hu058_crc8(&f[2], 21);
}

static void test_crc_vectors(void) {
  const uint8_t check[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  assert(hu058_crc8(check, 0) == 0x00);
  assert(hu058_crc8(check, 9) == 0xA1);
}

static void test_crc_and_rx_parser(void) {
  Hu058RxParser p;
  Hu058Cmd cmd;
  uint8_t f[HU058_CMD_FRAME_LEN];
  uint8_t i;

  hu058_rx_init(&p);
  build_test_cmd_frame(f, 5, 0x01);

  /* Corrupt CRC must be rejected, then valid frame with leading garbage accepted */
  f[23] ^= 0xFF;
  for (i = 0; i < HU058_CMD_FRAME_LEN; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  /* Leading bootloader noise including false 0xAA byte */
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0x13, &cmd) == 0);
  f[23] = hu058_crc8(&f[2], 21);
  for (i = 0; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
  assert(cmd.digits[0] == '1' && cmd.digits[3] == '4');
  assert(cmd.annunciators == 0x03);
  assert(cmd.display_on == 1 && cmd.brightness == 11);
  assert(cmd.alarm_seq == 5 && cmd.buzzer_pattern == 1 && cmd.buzzer_passive == 0);
}

static void test_rx_consecutive_aa_and_clamping(void) {
  Hu058RxParser p;
  Hu058Cmd cmd;
  uint8_t f[HU058_CMD_FRAME_LEN];
  uint8_t i;

  hu058_rx_init(&p);
  build_test_cmd_frame(f, 9, 0x06); /* pattern=2, passive=1 */
  f[8] = 0x0F; /* display_on=0, brightness=15 */
  f[12] = 9;   /* digit 1 R > 7 -> clamped to 7 */
  f[13] = 255; /* digit 1 G > 7 -> clamped to 7 */
  f[14] = 4;   /* digit 1 B */
  f[23] = hu058_crc8(&f[2], 21);

  /* Consecutive 0xAA bytes before 0x55 must resynchronize cleanly */
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  for (i = 1; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
  assert(cmd.display_on == 0 && cmd.brightness == 15);
  assert(cmd.rgb[1][0] == 7 && cmd.rgb[1][1] == 7 && cmd.rgb[1][2] == 4);
  assert(cmd.buzzer_pattern == 2 && cmd.buzzer_passive == 1);
  assert(cmd.alarm_seq == 9);

  /* Wrong frame type with valid CRC must be rejected */
  f[2] = 0x02;
  f[23] = hu058_crc8(&f[2], 21);
  for (i = 0; i < HU058_CMD_FRAME_LEN; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }

  /* Another consecutive 0xAA 0xAA 0xAA 0x55 sequence */
  f[2] = 0x01;
  f[23] = hu058_crc8(&f[2], 21);
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  for (i = 0; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
}

static void test_status_frame_and_alarm_silence(void) {
  uint8_t tx[HU058_STATUS_FRAME_LEN];
  Hu058AlarmState st = {7, 0};

  assert(hu058_alarm_should_ring(&st, 0) == 0);
  assert(hu058_alarm_should_ring(&st, 1) == 1);
  hu058_alarm_on_button_press(&st);
  assert(st.silenced_seq == 7);
  /* Stale heartbeat with same alarm_seq=7 must NOT re-enable ringing */
  assert(hu058_alarm_should_ring(&st, 1) == 0);
  /* No active alarm (seq=0) must NOT ring and button press leaves silenced_seq=7 */
  st.active_alarm_seq = 0;
  assert(hu058_alarm_should_ring(&st, 1) == 0);
  hu058_alarm_on_button_press(&st);
  assert(st.silenced_seq == 7);
  /* Next alarm_seq=8 rings again */
  st.active_alarm_seq = 8;
  assert(hu058_alarm_should_ring(&st, 1) == 1);

  hu058_build_status_frame(tx, 0x01, 7, 512, 1000);
  assert(tx[0] == 0x55 && tx[1] == 0xAA && tx[2] == 0x02);
  assert(tx[3] == 0x01 && tx[4] == 7);
  assert(tx[5] == 0x00 && tx[6] == 0x02); /* 512 LE */
  assert(tx[7] == 0xE8 && tx[8] == 0x03); /* 1000 LE */
  assert(tx[9] == hu058_crc8(&tx[2], 7));
}

int main(void) {
  test_crc_vectors();
  test_crc_and_rx_parser();
  test_rx_consecutive_aa_and_clamping();
  test_status_frame_and_alarm_silence();
  printf("test_stc_logic: protocol PASS\n");
  return 0;
}
