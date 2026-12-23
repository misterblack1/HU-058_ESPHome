#include "display_map.h"

/* AiP33628 IS[3:0] is transmitted bit-reversed in bits 24..27 of the frame. */
const uint8_t IS_WIRE[16] = {
  0x0U, 0x8U, 0x4U, 0xCU,
  0x2U, 0xAU, 0x6U, 0xEU,
  0x1U, 0x9U, 0x5U, 0xDU,
  0x3U, 0xBU, 0x7U, 0xFU
};

/* Stock 1/4-duty shorted COM pair scan order. */
const uint8_t COM_SEQ[4] = {0x30U, 0x0CU, 0x03U, 0xC0U};

typedef struct {
  uint8_t d_drv1;
  uint8_t d_drv2;
  uint8_t is_high;
} ComSlotMap;

static const ComSlotMap COM_MAP[4] = {
  {0U, 2U, 0U}, /* 0x30: Digit 0 (COM low),  Digit 2 (COM low)  */
  {1U, 3U, 1U}, /* 0x0C: Digit 1 (COM high), Digit 3 (COM high) */
  {1U, 3U, 0U}, /* 0x03: Digit 1 (COM low),  Digit 3 (COM low)  */
  {0U, 2U, 1U}  /* 0xC0: Digit 0 (COM high), Digit 2 (COM high) */
};

/* Annunciator bitmasks per digit: bit0=colon_up, bit1=colon_lo, bit2=AM, bit3=dash, bit4=deg. */
static const uint8_t ANNUN_HI_MASK[4] = {0x04U, 0x01U, 0x08U, 0x10U};
static const uint8_t ANNUN_LO_MASK[4] = {0x00U, 0x02U, 0x00U, 0x00U};

uint8_t hu058_glyph(uint8_t ch) {
  switch (ch) {
    case '0': return 0x3FU;
    case '1': return 0x06U;
    case '2': return 0x5BU;
    case '3': return 0x4FU;
    case '4': return 0x66U;
    case '5': return 0x6DU;
    case '6': return 0x7DU;
    case '7': return 0x07U;
    case '8': return 0x7FU;
    case '9': return 0x6FU;
    case '-': return 0x40U;
    case ' ': return 0x00U;
    case 'A': return 0x77U;
    case 'b': return 0x7CU;
    case 'C': return 0x39U;
    case 'c': return 0x58U;
    case 'd': return 0x5EU;
    case 'E': return 0x79U;
    case 'F': return 0x71U;
    case 'H': return 0x76U;
    case 'h': return 0x74U;
    case 'L': return 0x38U;
    case 'n': return 0x54U;
    case 'o': return 0x5CU;
    case 'P': return 0x73U;
    case 'r': return 0x50U;
    case 't': return 0x78U;
    case 'U': return 0x3EU;
    case 'u': return 0x1CU;
    case 'y': return 0x6EU;
    default:  return 0x00U;
  }
}

/* Map segments A..D (bits 0..3) and COM-high annunciator to LED1..5 (bits 0..4). */
static uint8_t digit_hi_leds(uint8_t glyph, uint8_t annun_on) {
  uint8_t leds = 0U;
  if (annun_on) {
    leds |= 0x01U;
  }
  if (glyph & 0x08U) {
    leds |= 0x02U;
  }
  if (glyph & 0x04U) {
    leds |= 0x04U;
  }
  if (glyph & 0x02U) {
    leds |= 0x08U;
  }
  if (glyph & 0x01U) {
    leds |= 0x10U;
  }
  return leds;
}

/* Map segments E..G (bits 4..6) and COM-low annunciator to LED1..5 (bits 0..4). */
static uint8_t digit_lo_leds(uint8_t glyph, uint8_t annun2_on) {
  uint8_t leds = 0U;
  if (annun2_on) {
    leds |= 0x01U;
  }
  if (glyph & 0x40U) {
    leds |= 0x04U;
  }
  if (glyph & 0x20U) {
    leds |= 0x08U;
  }
  if (glyph & 0x10U) {
    leds |= 0x10U;
  }
  return leds;
}

/* Build 3-bit BGR mask (bit0=B, bit1=G, bit2=R) for one BAM bitplane (0..2). */
static uint8_t digit_bgr_plane(const uint8_t rgb[3], uint8_t bit) {
  uint8_t bgr = 0U;
  uint8_t r = (rgb[0] > 7U) ? 7U : rgb[0];
  uint8_t g = (rgb[1] > 7U) ? 7U : rgb[1];
  uint8_t b = (rgb[2] > 7U) ? 7U : rgb[2];

  if ((b >> bit) & 0x01U) {
    bgr |= 0x01U;
  }
  if ((g >> bit) & 0x01U) {
    bgr |= 0x02U;
  }
  if ((r >> bit) & 0x01U) {
    bgr |= 0x04U;
  }
  return bgr;
}

/* Expand active LED1..5 bits into 16-bit SEG1..15 sink mask (SEG0 unused). */
static uint16_t expand_leds_to_ss(uint8_t leds, uint8_t bgr) {
  uint16_t ss = 0U;
  uint8_t k;

  if (leds == 0U || bgr == 0U) {
    return 0U;
  }
  for (k = 0U; k < 5U; k++) {
    if (leds & (uint8_t)(1U << k)) {
      ss = (uint16_t)(ss | ((uint16_t)bgr << (uint8_t)(1U + (uint8_t)(k * 3U))));
    }
  }
  return ss;
}

void hu058_render_schedule(const Hu058Cmd *cmd, ScanSchedule *out) {
  uint8_t leds_hi[4];
  uint8_t leds_lo[4];
  uint8_t d;
  uint8_t c;
  uint8_t b;
  uint8_t br;
  uint8_t g;

  br = (cmd->brightness > 15U) ? 15U : cmd->brightness;
  out->is_wire = IS_WIRE[br];
  out->count = 0U;

  for (d = 0U; d < 4U; d++) {
    if (cmd->display_on != 0U) {
      g = hu058_glyph(cmd->digits[d]);
      leds_hi[d] = digit_hi_leds(g, (uint8_t)((cmd->annunciators & ANNUN_HI_MASK[d]) != 0U));
      leds_lo[d] = digit_lo_leds(g, (uint8_t)((cmd->annunciators & ANNUN_LO_MASK[d]) != 0U));
    } else {
      leds_hi[d] = 0U;
      leds_lo[d] = 0U;
    }
  }

  for (c = 0U; c < 4U; c++) {
    uint8_t d0 = COM_MAP[c].d_drv1;
    uint8_t d1 = COM_MAP[c].d_drv2;
    uint8_t l0 = COM_MAP[c].is_high ? leds_hi[d0] : leds_lo[d0];
    uint8_t l1 = COM_MAP[c].is_high ? leds_hi[d1] : leds_lo[d1];

    for (b = 0U; b < 3U; b++) {
      uint16_t ss0 = expand_leds_to_ss(l0, digit_bgr_plane(cmd->rgb[d0], b));
      uint16_t ss1 = expand_leds_to_ss(l1, digit_bgr_plane(cmd->rgb[d1], b));
      uint8_t w = (uint8_t)(1U << b);

      if (b > 0U &&
          ss0 == out->step[out->count - 1U].ss0 &&
          ss1 == out->step[out->count - 1U].ss1) {
        out->step[out->count - 1U].units = (uint8_t)(out->step[out->count - 1U].units + w);
      } else {
        out->step[out->count].units = w;
        out->step[out->count].cs = COM_SEQ[c];
        out->step[out->count].ss0 = ss0;
        out->step[out->count].ss1 = ss1;
        out->count++;
      }
    }
  }
}
