#ifndef HU058_HW_IO_H
#define HU058_HW_IO_H

#include <stdint.h>
#include "display_map.h"

void hw_init(void);
void hw_service_display(void);
void hw_set_schedule(const ScanSchedule *next);
void hw_set_buzzer(uint8_t active, uint8_t passive_tone);
uint8_t hw_uart_read_byte(uint8_t *out);
uint8_t hw_uart_send_buf(const uint8_t *buf, uint8_t len);
uint16_t hw_adc_read(uint8_t channel);
uint8_t hw_read_buttons(void);
uint32_t hw_millis(void);

/*
 * SDCC requires interrupt prototypes to be visible in the translation unit
 * defining main() so all interrupt vector entries are emitted.
 */
#ifdef __SDCC
void isr_timer0(void) __interrupt(1);
void isr_timer1(void) __interrupt(3);
void isr_int2(void)   __interrupt(10);
void isr_timer2(void) __interrupt(12);
#endif

#endif /* HU058_HW_IO_H */
