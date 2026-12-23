#include "hw_io.h"
#include "stc8g.h"

/*
 * 24.000 MHz 1T timer reload constants (reload = 65536 - ticks):
 * - Timer0 RX half-bit: 52 us      -> 1248 ticks -> 64288 = 0xFB20
 * - Timer0 RX full-bit: 104.167 us -> 2500 ticks -> 63036 = 0xF63C
 * - Timer1 scan tick:   80 us      -> 1920 ticks -> 63616 = 0xF880
 * - Timer2 TX 9600 Hz:  104.167 us -> 2500 ticks -> 63036 = 0xF63C
 */
#define T0_HALF_HI 0xFBU
#define T0_HALF_LO 0x20U
#define T0_BIT_HI  0xF6U
#define T0_BIT_LO  0x3CU

#define T1_TICK_HI 0xF8U
#define T1_TICK_LO 0x80U

#define T2_BIT_HI  0xF6U
#define T2_BIT_LO  0x3CU

#define RX_BUF_SIZE 32U
#define RX_BUF_MASK 0x1FU
#define TX_BUF_SIZE 32U
#define TX_BUF_MASK 0x1FU

/* Passive buzzer toggle every 3 * 80 us = 240 us half-period (~2.08 kHz). */
#define TONE_HALF_TICKS 3U

/* Double-buffered BAM schedules in XRAM to preserve 256 B internal RAM. */
static HU058_XDATA ScanSchedule g_sched[2];
static volatile HU058_DATA uint8_t g_active_buf = 0U;
static volatile HU058_DATA uint8_t g_swap_pending = 0U;
static HU058_DATA uint8_t g_step_idx = 0U;
static HU058_DATA uint8_t g_step_wait = 0U;

/* Latched next frame handed from Timer1 ISR to hw_service_display() in main loop. */
static volatile HU058_DATA uint8_t g_scan_due = 0U;
static volatile HU058_DATA uint16_t g_latched_ss0 = 0U;
static volatile HU058_DATA uint16_t g_latched_ss1 = 0U;
static volatile HU058_DATA uint8_t g_latched_cs = 0U;
static volatile HU058_DATA uint8_t g_latched_is_wire = 0U;

/* Last valid ADC sample per HU-058D channel (returned on rare timeout). */
static uint16_t g_last_adc_ntc = 0U;
static uint16_t g_last_adc_ldr = 0U;

/* System millisecond clock driven by Timer1 80 us accumulator. */
static volatile HU058_DATA uint32_t g_ms = 0UL;
static HU058_DATA uint16_t g_us_acc = 0U;

/* Buzzer output state shared between hw_set_buzzer() and Timer1 ISR. */
static volatile HU058_DATA uint8_t g_passive_tone_on = 0U;
static HU058_DATA uint8_t g_tone_ticks = 0U;

/* Software UART RX state (INT2 falling edge + Timer0). */
static HU058_XDATA uint8_t g_rx_buf[RX_BUF_SIZE];
static volatile HU058_DATA uint8_t g_rx_head = 0U;
static volatile HU058_DATA uint8_t g_rx_tail = 0U;
static HU058_DATA uint8_t g_rx_state = 0U; /* 0=idle, 1=start verify, 2=data, 3=stop */
static HU058_DATA uint8_t g_rx_bit = 0U;
static HU058_DATA uint8_t g_rx_byte = 0U;

/* Software UART TX state (Timer2 at 9600 Hz). */
static HU058_XDATA uint8_t g_tx_buf[TX_BUF_SIZE];
static volatile HU058_DATA uint8_t g_tx_head = 0U;
static volatile HU058_DATA uint8_t g_tx_tail = 0U;
static volatile HU058_DATA uint8_t g_tx_active = 0U;
static HU058_DATA uint8_t g_tx_state = 0U; /* 0=idle/load, 1..8=data bits, 9=stop bit */
static HU058_DATA uint8_t g_tx_byte = 0U;

/*
 * Busy-wait >= 300 us at 24 MHz (1T) before the first AiP33628 frame.
 * docs/aip33628-protocol.md specifies ignoring commands for the first 200 us
 * after power-on reset.
 */
static void por_delay_300us(void) {
  volatile uint16_t i;
  for (i = 0U; i < 1200U; i++) {
  }
}

static void copy_schedule(HU058_XDATA ScanSchedule *dst, const ScanSchedule *src) {
  uint8_t i;
  uint8_t count = src->count;

  if (count > 12U) {
    count = 12U;
  }
  dst->count = count;
  dst->is_wire = src->is_wire;
  for (i = 0U; i < count; i++) {
    dst->step[i].units = src->step[i].units;
    dst->step[i].cs = src->step[i].cs;
    dst->step[i].ss0 = src->step[i].ss0;
    dst->step[i].ss1 = src->step[i].ss1;
  }
}

void hw_init(void) {
  uint8_t i;

  /* Safe initial output latches before enabling push-pull drivers */
  P1_0 = 0;
  P1_1 = 0;
  P3_0 = 1; /* S1 weak pull-up */
  P3_1 = 1; /* S2 weak pull-up */
  P3_2 = 1; /* Buzzer OFF (PNP active LOW) */
  P3_5 = 0;
  P3_6 = 1; /* RXD_2 weak pull-up */
  P3_7 = 1; /* TXD_2 idle HIGH */
  P5_4 = 0;

  /* P1.0/P1.1 push-pull, P1.6/P1.7 high-impedance analog inputs */
  P1M1 = (uint8_t)((P1M1 & (uint8_t)~0xC3U) | 0xC0U);
  P1M0 = (uint8_t)((P1M0 & (uint8_t)~0xC3U) | 0x03U);

  /* P3.2/P3.5/P3.7 push-pull, P3.0/P3.1/P3.6 quasi-bidirectional */
  P3M1 = (uint8_t)(P3M1 & (uint8_t)~0xE7U);
  P3M0 = (uint8_t)((P3M0 & (uint8_t)~0xE7U) | 0xA4U);

  /* P5.4 push-pull */
  P5M1 = (uint8_t)(P5M1 & (uint8_t)~0x10U);
  P5M0 = (uint8_t)(P5M0 | 0x10U);

  /* Default blank schedule before main() loads the initial display */
  g_sched[0].count = 4U;
  g_sched[0].is_wire = 0U;
  for (i = 0U; i < 4U; i++) {
    g_sched[0].step[i].units = 7U;
    g_sched[0].step[i].cs = COM_SEQ[i];
    g_sched[0].step[i].ss0 = 0U;
    g_sched[0].step[i].ss1 = 0U;
  }
  copy_schedule(&g_sched[1], &g_sched[0]);
  g_active_buf = 0U;
  g_swap_pending = 0U;
  g_step_idx = 0U;
  g_step_wait = 0U;
  g_scan_due = 0U;
  g_latched_ss0 = 0U;
  g_latched_ss1 = 0U;
  g_latched_cs = 0U;
  g_latched_is_wire = 0U;

  /* Power on 10-bit right-aligned ADC with slowest clock divider */
  ADCCFG = (uint8_t)(ADCCFG_RESFMT | ADCCFG_SPEED_SLOW);
  ADC_CONTR = ADC_CONTR_POWER;

  /* Timers 0, 1, and 2 in 1T mode; Timer 0 and Timer 1 in Mode 0 (16-bit auto-reload) */
  TMOD = 0x00U;
  AUXR = (uint8_t)((AUXR & (uint8_t)~(AUXR_T2R | AUXR_T2CT)) |
                   AUXR_T0x12 | AUXR_T1x12 | AUXR_T2x12);

  /* Configure Timer0 idle until INT2 start-bit falling edge */
  TR0 = 0;
  TF0 = 0;
  TH0 = T0_BIT_HI;
  TL0 = T0_BIT_LO;

  /* Configure Timer2 idle until TX bytes are queued */
  T2H = T2_BIT_HI;
  T2L = T2_BIT_LO;
  AUXINTIF &= (uint8_t)~(AUXINTIF_INT2IF | AUXINTIF_T2IF);

  /* Interrupt priorities: Timer0 highest (level 3); Timer1/INT2/Timer2 at level 0 */
  IPH = (uint8_t)((IPH & (uint8_t)~IPH_PT1H) | IPH_PT0H);
  PT0 = 1;
  PT1 = 0;

  /* Ensure AiP33628 POR window (>= 200 us) has passed before Timer1 sends frames */
  por_delay_300us();

  /* Start Timer1 at 80 us auto-reload */
  TR1 = 0;
  TF1 = 0;
  TH1 = T1_TICK_HI;
  TL1 = T1_TICK_LO;
  TR1 = 1;

  /* Enable Timer0, Timer1, Timer2, and INT2 interrupts */
  ET0 = 1;
  ET1 = 1;
  IE2 |= IE2_ET2;
  INTCLKO |= INTCLKO_EX2;
  EA = 1;
}

/*
 * Shift the latched 30-bit AiP33628 frame to both buses outside ISR context so
 * INT2 (RX start bit), Timer0 (RX sampling), Timer1, and Timer2 (TX edges) can
 * preempt with ~1 us latency. AiP33628 accepts arbitrary clock pauses.
 */
void hw_service_display(void) {
  uint8_t s0l;
  uint8_t s0h;
  uint8_t s1l;
  uint8_t s1h;
  uint8_t cs;
  uint8_t is_wire;
  uint8_t i;

  if (!g_scan_due) {
    return;
  }

  ET1 = 0;
  if (!g_scan_due) {
    ET1 = 1;
    return;
  }
  s0l = (uint8_t)(g_latched_ss0 & 0xFFU);
  s0h = (uint8_t)((g_latched_ss0 >> 8) & 0xFFU);
  s1l = (uint8_t)(g_latched_ss1 & 0xFFU);
  s1h = (uint8_t)((g_latched_ss1 >> 8) & 0xFFU);
  cs = g_latched_cs;
  is_wire = g_latched_is_wire;
  g_scan_due = 0U;
  ET1 = 1;

  P3_5 = 0;
  P1_0 = 0;
  P5_4 = 0;
  P1_1 = 0;

  /* Bits 0..7: SS[7:0] */
  for (i = 0U; i < 8U; i++) {
    P5_4 = (s0l & 0x01U) ? 1 : 0;
    P1_1 = (s1l & 0x01U) ? 1 : 0;
    s0l >>= 1;
    s1l >>= 1;
    P3_5 = 1;
    P1_0 = 1;
    P3_5 = 0;
    P1_0 = 0;
  }

  /* Bits 8..15: SS[15:8] */
  for (i = 0U; i < 8U; i++) {
    P5_4 = (s0h & 0x01U) ? 1 : 0;
    P1_1 = (s1h & 0x01U) ? 1 : 0;
    s0h >>= 1;
    s1h >>= 1;
    P3_5 = 1;
    P1_0 = 1;
    P3_5 = 0;
    P1_0 = 0;
  }

  /* Bits 16..23: CS[7:0] (identical on both drivers) */
  for (i = 0U; i < 8U; i++) {
    if (cs & 0x01U) {
      P5_4 = 1;
      P1_1 = 1;
    } else {
      P5_4 = 0;
      P1_1 = 0;
    }
    cs >>= 1;
    P3_5 = 1;
    P1_0 = 1;
    P3_5 = 0;
    P1_0 = 0;
  }

  /* Bits 24..27: IS_WIRE[3:0] (already bit-reversed, sent LSB first) */
  for (i = 0U; i < 4U; i++) {
    if (is_wire & 0x01U) {
      P5_4 = 1;
      P1_1 = 1;
    } else {
      P5_4 = 0;
      P1_1 = 0;
    }
    is_wire >>= 1;
    P3_5 = 1;
    P1_0 = 1;
    P3_5 = 0;
    P1_0 = 0;
  }

  /* Bit 28: reserved 0 */
  P5_4 = 0;
  P1_1 = 0;
  P3_5 = 1;
  P1_0 = 1;
  P3_5 = 0;
  P1_0 = 0;

  /* Bit 29: reserved 0; hold CLK high for latch edge */
  P3_5 = 1;
  P1_0 = 1;

  /* DATA rising edge while CLK is high loads output latches on both chips */
  P5_4 = 1;
  P1_1 = 1;
  P5_4 = 0;
  P1_1 = 0;
  P3_5 = 0;
  P1_0 = 0;
}

void hw_set_schedule(const ScanSchedule *next) {
  uint8_t back;

  /* Clear any pending swap atomically so ISR cannot flip g_active_buf during copy */
  ET1 = 0;
  g_swap_pending = 0U;
  back = (uint8_t)(g_active_buf ^ 1U);
  ET1 = 1;

  copy_schedule(&g_sched[back], next);

  ET1 = 0;
  g_swap_pending = 1U;
  ET1 = 1;
}

void hw_set_buzzer(uint8_t active, uint8_t passive_tone) {
  ET1 = 0;
  if (!active) {
    g_passive_tone_on = 0U;
    g_tone_ticks = 0U;
    P3_2 = 1;
  } else if (!passive_tone) {
    g_passive_tone_on = 0U;
    g_tone_ticks = 0U;
    P3_2 = 0;
  } else {
    if (!g_passive_tone_on) {
      g_tone_ticks = 0U;
      P3_2 = 0;
    }
    g_passive_tone_on = 1U;
  }
  ET1 = 1;
}

uint8_t hw_uart_read_byte(uint8_t *out) {
  uint8_t tail = g_rx_tail;

  if (g_rx_head == tail) {
    return 0U;
  }
  *out = g_rx_buf[tail];
  g_rx_tail = (uint8_t)((tail + 1U) & RX_BUF_MASK);
  return 1U;
}

uint8_t hw_uart_send_buf(const uint8_t *buf, uint8_t len) {
  uint8_t i;
  uint8_t used;
  uint8_t free_space;

  if (len == 0U) {
    return 1U;
  }

  IE2 &= (uint8_t)~IE2_ET2;
  used = (uint8_t)((g_tx_head - g_tx_tail) & TX_BUF_MASK);
  free_space = (uint8_t)((TX_BUF_SIZE - 1U) - used);
  if (len > free_space) {
    IE2 |= IE2_ET2;
    return 0U;
  }
  for (i = 0U; i < len; i++) {
    g_tx_buf[g_tx_head] = buf[i];
    g_tx_head = (uint8_t)((g_tx_head + 1U) & TX_BUF_MASK);
  }
  if (!g_tx_active) {
    g_tx_state = 0U;
    g_tx_active = 1U;
    AUXINTIF &= (uint8_t)~AUXINTIF_T2IF;
    T2H = T2_BIT_HI;
    T2L = T2_BIT_LO;
    AUXR |= AUXR_T2R;
  }
  IE2 |= IE2_ET2;
  return 1U;
}

uint16_t hw_adc_read(uint8_t channel) {
  uint8_t ch = (uint8_t)(channel & ADC_CONTR_CH_MASK);
  uint16_t timeout = 2000U;
  uint16_t val;

  ADC_RES = 0U;
  ADC_RESL = 0U;
  ADC_CONTR = (uint8_t)(ADC_CONTR_POWER | ch);
  __asm
    nop
    nop
    nop
    nop
  __endasm;
  ADC_CONTR = (uint8_t)(ADC_CONTR_POWER | ADC_CONTR_START | ch);

  while (((ADC_CONTR & ADC_CONTR_FLAG) == 0U) && (timeout > 0U)) {
    hw_service_display();
    timeout--;
  }

  if ((ADC_CONTR & ADC_CONTR_FLAG) != 0U) {
    val = (uint16_t)(((uint16_t)(ADC_RES & 0x03U) << 8) | ADC_RESL);
    ADC_CONTR = (uint8_t)(ADC_CONTR_POWER | ch); /* Clear ADC_FLAG and ADC_START */
    if (ch == HU058_ADC_CH_NTC) {
      g_last_adc_ntc = val;
    } else if (ch == HU058_ADC_CH_LDR) {
      g_last_adc_ldr = val;
    }
    return val;
  }

  ADC_CONTR = (uint8_t)(ADC_CONTR_POWER | ch); /* Clear ADC_FLAG and ADC_START */
  if (ch == HU058_ADC_CH_NTC) {
    return g_last_adc_ntc;
  }
  if (ch == HU058_ADC_CH_LDR) {
    return g_last_adc_ldr;
  }
  return 0U;
}

uint8_t hw_read_buttons(void) {
  uint8_t state = 0U;

  if (!P3_0) {
    state |= 0x01U; /* S1 / P3.0 (Button 1 / SW2) */
  }
  if (!P3_1) {
    state |= 0x02U; /* S2 / P3.1 (Button 2 / SW1) */
  }
  return state;
}

uint32_t hw_millis(void) {
  uint32_t ms;

  ET1 = 0;
  ms = g_ms;
  ET1 = 1;
  return ms;
}

void isr_int2(void) __interrupt(10) {
  AUXINTIF &= (uint8_t)~AUXINTIF_INT2IF;
  if (g_rx_state == 0U) {
    INTCLKO &= (uint8_t)~INTCLKO_EX2;
    g_rx_state = 1U;
    TR0 = 0;
    TF0 = 0;
    TH0 = T0_HALF_HI;
    TL0 = T0_HALF_LO;
    TR0 = 1;
    /* In STC8G Mode 0, writes while TR0==1 populate RL_TH0/RL_TL0 for next reload */
    TH0 = T0_BIT_HI;
    TL0 = T0_BIT_LO;
  }
}

void isr_timer0(void) __interrupt(1) {
  uint8_t next;

  if (g_rx_state == 1U) {
    if (!P3_6) {
      g_rx_byte = 0U;
      g_rx_bit = 0U;
      g_rx_state = 2U;
    } else {
      TR0 = 0;
      TF0 = 0;
      g_rx_state = 0U;
      AUXINTIF &= (uint8_t)~AUXINTIF_INT2IF;
      INTCLKO |= INTCLKO_EX2;
    }
  } else if (g_rx_state == 2U) {
    g_rx_byte >>= 1;
    if (P3_6) {
      g_rx_byte |= 0x80U;
    }
    g_rx_bit++;
    if (g_rx_bit >= 8U) {
      g_rx_state = 3U;
    }
  } else {
    TR0 = 0;
    TF0 = 0;
    if (g_rx_state == 3U && P3_6) {
      next = (uint8_t)((g_rx_head + 1U) & RX_BUF_MASK);
      if (next != g_rx_tail) {
        g_rx_buf[g_rx_head] = g_rx_byte;
        g_rx_head = next;
      }
    }
    g_rx_state = 0U;
    AUXINTIF &= (uint8_t)~AUXINTIF_INT2IF;
    INTCLKO |= INTCLKO_EX2;
  }
}

void isr_timer1(void) __interrupt(3) {
  const HU058_XDATA ScanSchedule *sched;
  const HU058_XDATA BamStep *st;

  /* Accurate 1 ms accumulator from 80 us ticks (25 ticks = exactly 2 ms) */
  g_us_acc = (uint16_t)(g_us_acc + 80U);
  if (g_us_acc >= 1000U) {
    g_us_acc = (uint16_t)(g_us_acc - 1000U);
    g_ms++;
  }

  /* Passive buzzer tone (~2.08 kHz) */
  if (g_passive_tone_on) {
    g_tone_ticks++;
    if (g_tone_ticks >= TONE_HALF_TICKS) {
      g_tone_ticks = 0U;
      P3_2 = !P3_2;
    }
  }

  /* Display BAM scan step countdown; heavy bit-bang runs in hw_service_display() */
  if (g_step_wait > 0U) {
    g_step_wait--;
    return;
  }

  sched = &g_sched[g_active_buf];
  if (sched->count == 0U) {
    g_step_wait = 1U;
    return;
  }
  if (g_step_idx >= sched->count) {
    g_step_idx = 0U;
  }

  st = &sched->step[g_step_idx];
  g_latched_ss0 = st->ss0;
  g_latched_ss1 = st->ss1;
  g_latched_cs = st->cs;
  g_latched_is_wire = sched->is_wire;
  g_scan_due = 1U;
  g_step_wait = (st->units > 0U) ? (uint8_t)(st->units - 1U) : 0U;

  g_step_idx++;
  if (g_step_idx >= sched->count) {
    g_step_idx = 0U;
    if (g_swap_pending) {
      g_active_buf = (uint8_t)(g_active_buf ^ 1U);
      g_swap_pending = 0U;
    }
  }
}

void isr_timer2(void) __interrupt(12) {
  AUXINTIF &= (uint8_t)~AUXINTIF_T2IF;

  if (g_tx_state == 0U) {
    if (g_tx_head == g_tx_tail) {
      AUXR &= (uint8_t)~AUXR_T2R;
      g_tx_active = 0U;
      P3_7 = 1;
    } else {
      g_tx_byte = g_tx_buf[g_tx_tail];
      g_tx_tail = (uint8_t)((g_tx_tail + 1U) & TX_BUF_MASK);
      P3_7 = 0; /* Start bit */
      g_tx_state = 1U;
    }
  } else if (g_tx_state <= 8U) {
    P3_7 = (g_tx_byte & 0x01U) ? 1 : 0;
    g_tx_byte >>= 1;
    g_tx_state++;
  } else {
    P3_7 = 1; /* Stop bit */
    g_tx_state = 0U;
  }
}
