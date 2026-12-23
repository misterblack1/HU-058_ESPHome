#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/protocol.h"
#include "../src/display_map.h"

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

static void test_rx_early_type_bailout(void) {
  Hu058RxParser p;
  Hu058Cmd cmd;
  uint8_t f[HU058_CMD_FRAME_LEN];
  uint8_t i;

  hu058_rx_init(&p);
  build_test_cmd_frame(f, 12, 0x01);

  /* False 0xAA 0x55 0x99 immediately before a real 0xAA 0x55 0x01 frame must resync */
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0x55, &cmd) == 0);
  assert(hu058_rx_push(&p, 0x99, &cmd) == 0);
  assert(p.state == 0 && p.idx == 0);
  for (i = 0; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
  assert(cmd.alarm_seq == 12);

  /* False 0xAA 0x55 followed by 0xAA (start of real frame) must resync without losing 0xAA */
  build_test_cmd_frame(f, 13, 0x02);
  assert(hu058_rx_push(&p, 0xAA, &cmd) == 0);
  assert(hu058_rx_push(&p, 0x55, &cmd) == 0);
  for (i = 0; i < HU058_CMD_FRAME_LEN - 1; i++) {
    assert(hu058_rx_push(&p, f[i], &cmd) == 0);
  }
  assert(hu058_rx_push(&p, f[HU058_CMD_FRAME_LEN - 1], &cmd) == 1);
  assert(cmd.alarm_seq == 13 && cmd.buzzer_pattern == 2);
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

static void test_is_wire_and_glyphs(void) {
  uint8_t i;

  assert(IS_WIRE[0] == 0x0U);
  assert(IS_WIRE[1] == 0x8U);
  assert(IS_WIRE[2] == 0x4U);
  assert(IS_WIRE[11] == 0xDU);
  assert(IS_WIRE[15] == 0xFU);
  for (i = 0; i < 16U; i++) {
    assert(IS_WIRE[IS_WIRE[i]] == i);
  }

  assert(COM_SEQ[0] == 0x30U);
  assert(COM_SEQ[1] == 0x0CU);
  assert(COM_SEQ[2] == 0x03U);
  assert(COM_SEQ[3] == 0xC0U);

  assert(hu058_glyph('0') == 0x3FU);
  assert(hu058_glyph('1') == 0x06U);
  assert(hu058_glyph('8') == 0x7FU);
  assert(hu058_glyph('-') == 0x40U);
  assert(hu058_glyph(' ') == 0x00U);
  assert(hu058_glyph('?') == 0x00U);
  assert(hu058_glyph('A') == 0x77U);
  assert(hu058_glyph('y') == 0x6EU);
}

static void test_bam_render_and_collapse(void) {
  Hu058Cmd cmd;
  ScanSchedule out;
  uint8_t i;
  uint8_t sum_c0;
  uint8_t steps_c0;

  memset(&cmd, 0, sizeof(cmd));
  cmd.digits[0] = '1';
  cmd.digits[1] = ' ';
  cmd.digits[2] = ' ';
  cmd.digits[3] = ' ';
  cmd.display_on = 1U;
  cmd.brightness = 11U;
  for (i = 0; i < 4U; i++) {
    cmd.rgb[i][0] = 7U;
    cmd.rgb[i][1] = 0U;
    cmd.rgb[i][2] = 0U;
  }

  /* 1. Saturated color collapses each COM pair into 1 step of 7 units */
  hu058_render_schedule(&cmd, &out);
  assert(out.is_wire == 0xDU);
  assert(out.count == 4U);
  for (i = 0; i < 4U; i++) {
    assert(out.step[i].units == 7U);
    assert(out.step[i].cs == COM_SEQ[i]);
  }
  /* Digit 0 ('1' -> segments B & C on COM high 0xC0, Driver 1 red: SEG12 & SEG9) */
  assert(out.step[0].ss0 == 0U);
  assert(out.step[1].ss0 == 0U);
  assert(out.step[2].ss0 == 0U);
  assert(out.step[3].cs == 0xC0U);
  assert(out.step[3].ss0 == (uint16_t)((1U << 12) | (1U << 9)));
  assert(out.step[3].ss1 == 0U);

  /* 2. Mixed color keeps distinct BAM steps whose units sum to 7 for that COM pair */
  cmd.rgb[0][0] = 5U;
  cmd.rgb[0][1] = 2U;
  cmd.rgb[0][2] = 0U;
  hu058_render_schedule(&cmd, &out);
  assert(out.count == 6U); /* 1 + 1 + 1 + 3 steps */
  sum_c0 = 0U;
  steps_c0 = 0U;
  for (i = 0; i < out.count; i++) {
    if (out.step[i].cs == 0xC0U) {
      sum_c0 = (uint8_t)(sum_c0 + out.step[i].units);
      steps_c0++;
    }
  }
  assert(steps_c0 == 3U);
  assert(sum_c0 == 7U);
  /* Verify exact bitplane masks for R=5 (bits 0,2) and G=2 (bit 1) on 0xC0 */
  assert(out.step[3].units == 1U);
  assert(out.step[3].ss0 == (uint16_t)((1U << 12) | (1U << 9)));
  assert(out.step[4].units == 2U);
  assert(out.step[4].ss0 == (uint16_t)((1U << 11) | (1U << 8)));
  assert(out.step[5].units == 4U);
  assert(out.step[5].ss0 == (uint16_t)((1U << 12) | (1U << 9)));

  /* 3. Partial merge: R=3 (bits 0,1) merges weights 1+2=3, leaving 4 separate */
  cmd.rgb[0][0] = 3U;
  cmd.rgb[0][1] = 0U;
  cmd.rgb[0][2] = 0U;
  hu058_render_schedule(&cmd, &out);
  assert(out.count == 5U);
  assert(out.step[3].cs == 0xC0U && out.step[3].units == 3U);
  assert(out.step[3].ss0 == (uint16_t)((1U << 12) | (1U << 9)));
  assert(out.step[4].cs == 0xC0U && out.step[4].units == 4U);
  assert(out.step[4].ss0 == 0U);

  /* 4. Annunciators across blocks and colors (blue=SEG1, green=SEG2, red=SEG3) */
  memset(&cmd, 0, sizeof(cmd));
  cmd.digits[0] = ' ';
  cmd.digits[1] = ' ';
  cmd.digits[2] = ' ';
  cmd.digits[3] = ' ';
  cmd.display_on = 1U;
  cmd.brightness = 15U;
  cmd.annunciators = 0x1FU; /* all 5 annunciators */
  cmd.rgb[0][2] = 7U; /* digit 0 blue -> AM (0xC0, ss0, SEG1) */
  cmd.rgb[1][1] = 7U; /* digit 1 green -> colon upper (0x0C, ss0, SEG2) + lower (0x03, ss0, SEG2) */
  cmd.rgb[2][0] = 7U; /* digit 2 red -> date dash (0xC0, ss1, SEG3) */
  cmd.rgb[3][0] = 7U; /* digit 3 red -> degree (0x0C, ss1, SEG3) */
  hu058_render_schedule(&cmd, &out);
  assert(out.is_wire == 0xFU);
  assert(out.count == 4U);
  assert(out.step[0].cs == 0x30U && out.step[0].ss0 == 0U && out.step[0].ss1 == 0U);
  assert(out.step[1].cs == 0x0CU && out.step[1].ss0 == (uint16_t)(1U << 2) && out.step[1].ss1 == (uint16_t)(1U << 3));
  assert(out.step[2].cs == 0x03U && out.step[2].ss0 == (uint16_t)(1U << 2) && out.step[2].ss1 == 0U);
  assert(out.step[3].cs == 0xC0U && out.step[3].ss0 == (uint16_t)(1U << 1) && out.step[3].ss1 == (uint16_t)(1U << 3));

  /* 5. display_on == 0 blanks all 4 collapsed steps */
  cmd.display_on = 0U;
  hu058_render_schedule(&cmd, &out);
  assert(out.count == 4U);
  for (i = 0; i < 4U; i++) {
    assert(out.step[i].units == 7U);
    assert(out.step[i].cs == COM_SEQ[i]);
    assert(out.step[i].ss0 == 0U);
    assert(out.step[i].ss1 == 0U);
  }

  /* 6. Driver 2 ('8' white on digits 2 & 3), clamping, and worst-case 12 steps */
  memset(&cmd, 0, sizeof(cmd));
  cmd.digits[0] = '8';
  cmd.digits[1] = '8';
  cmd.digits[2] = '8';
  cmd.digits[3] = '8';
  cmd.display_on = 1U;
  cmd.brightness = 200U; /* clamped to 15 -> 0xF */
  for (i = 0; i < 4U; i++) {
    cmd.rgb[i][0] = 7U;
    cmd.rgb[i][1] = 7U;
    cmd.rgb[i][2] = 7U;
  }
  hu058_render_schedule(&cmd, &out);
  assert(out.is_wire == 0xFU);
  assert(out.count == 4U);
  assert(out.step[0].ss1 == 0xFF80U); /* 0x30 COM low: E,F,G = LED5,4,3 = SEG7..15 */
  assert(out.step[1].ss1 == 0xFFF0U); /* 0x0C COM high: A..D = LED5..2 = SEG4..15 */
  assert(out.step[2].ss1 == 0xFF80U); /* 0x03 COM low: E,F,G */
  assert(out.step[3].ss1 == 0xFFF0U); /* 0xC0 COM high: A..D */

  /* Worst-case 12 steps (4 COM pairs x 3 distinct BAM planes) */
  for (i = 0; i < 4U; i++) {
    cmd.rgb[i][0] = 5U;
    cmd.rgb[i][1] = 2U;
    cmd.rgb[i][2] = 0U;
  }
  hu058_render_schedule(&cmd, &out);
  assert(out.count == 12U);
  sum_c0 = 0U;
  for (i = 0; i < out.count; i++) {
    sum_c0 = (uint8_t)(sum_c0 + out.step[i].units);
  }
  assert(sum_c0 == 28U);
}

int main(void) {
  test_crc_vectors();
  test_crc_and_rx_parser();
  test_rx_consecutive_aa_and_clamping();
  test_rx_early_type_bailout();
  test_status_frame_and_alarm_silence();
  test_is_wire_and_glyphs();
  test_bam_render_and_collapse();
  printf("test_stc_logic: all PASS\n");
  return 0;
}
