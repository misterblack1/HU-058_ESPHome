#ifndef HU058_STC8G_H
#define HU058_STC8G_H

/*
 * Minimal SDCC SFR/bit definitions for the STC8G1K17-38I-DIP16 (1T 8051 core)
 * used on the HU-058D PCB at 24.000 MHz internal IRC.
 */

#ifdef __SDCC
#define HU058_DATA  __data
#define HU058_XDATA __xdata

/* Core and timer SFRs */
__sfr __at(0x87) PCON;
__sfr __at(0x88) TCON;
__sfr __at(0x89) TMOD;
__sfr __at(0x8A) TL0;
__sfr __at(0x8B) TL1;
__sfr __at(0x8C) TH0;
__sfr __at(0x8D) TH1;
__sfr __at(0x8E) AUXR;
__sfr __at(0x8F) INTCLKO;

/* Port 1 */
__sfr __at(0x90) P1;
__sfr __at(0x91) P1M1;
__sfr __at(0x92) P1M0;

/* Interrupt enable/priority SFRs */
__sfr __at(0xA8) IE;
__sfr __at(0xAF) IE2;
__sfr __at(0xB7) IPH;
__sfr __at(0xB8) IP;

/* Port 3 */
__sfr __at(0xB0) P3;
__sfr __at(0xB1) P3M1;
__sfr __at(0xB2) P3M0;

/* Peripheral switch 2 (EAXFR bit 7 unlocks extended RAM-mapped SFRs) */
__sfr __at(0xBA) P_SW2;

/* ADC SFRs */
__sfr __at(0xBC) ADC_CONTR;
__sfr __at(0xBD) ADC_RES;
__sfr __at(0xBE) ADC_RESL;
__sfr __at(0xDE) ADCCFG;

/* Port 5 */
__sfr __at(0xC8) P5;
__sfr __at(0xC9) P5M1;
__sfr __at(0xCA) P5M0;

/* Timer 2 reload/counter SFRs */
__sfr __at(0xD6) T2H;
__sfr __at(0xD7) T2L;

/* Auxiliary interrupt flags (not bit-addressable) */
__sfr __at(0xEF) AUXINTIF;

/* TCON bits (0x88) */
__sbit __at(0x8F) TF1;
__sbit __at(0x8E) TR1;
__sbit __at(0x8D) TF0;
__sbit __at(0x8C) TR0;

/* IE bits (0xA8) */
__sbit __at(0xAF) EA;
__sbit __at(0xAB) ET1;
__sbit __at(0xA9) ET0;

/* IP bits (0xB8) */
__sbit __at(0xBB) PT1;
__sbit __at(0xB9) PT0;

/* P1 bits (0x90) - HU-058D assignments */
__sbit __at(0x90) P1_0; /* CLK_1: AiP33628 driver 2 clock (minutes) */
__sbit __at(0x91) P1_1; /* DATA_1: AiP33628 driver 2 data (minutes) */
__sbit __at(0x96) P1_6; /* ADC6: NTC divider (R_T) */
__sbit __at(0x97) P1_7; /* ADC7: LDR divider (R_P) */

/* P3 bits (0xB0) - HU-058D assignments */
__sbit __at(0xB0) P3_0; /* S1: Button 1 / schematic SW2 (active low) */
__sbit __at(0xB1) P3_1; /* S2: Button 2 / schematic SW1 (active low) */
__sbit __at(0xB2) P3_2; /* R_B: PNP buzzer driver (0=ON, 1=OFF) */
__sbit __at(0xB5) P3_5; /* CLK: AiP33628 driver 1 clock (hours) */
__sbit __at(0xB6) P3_6; /* RXD_2 / INT2: ESP-01S GPIO2 TX -> MCU RX */
__sbit __at(0xB7) P3_7; /* TXD_2 / INT3: MCU TX -> ESP-01S GPIO3 RX */

/* P5 bits (0xC8) - HU-058D assignments */
__sbit __at(0xCC) P5_4; /* DATA: AiP33628 driver 1 data (hours) */

#else
#define HU058_DATA
#define HU058_XDATA
#endif /* __SDCC */

/* AUXR (0x8E) masks */
#define AUXR_T0x12 0x80U
#define AUXR_T1x12 0x40U
#define AUXR_T2R   0x10U
#define AUXR_T2CT  0x08U
#define AUXR_T2x12 0x04U

/* INTCLKO (0x8F) masks */
#define INTCLKO_EX4 0x40U
#define INTCLKO_EX3 0x20U
#define INTCLKO_EX2 0x10U

/* IE2 (0xAF) masks */
#define IE2_ET2 0x04U

/* IPH (0xB7) masks */
#define IPH_PT1H 0x08U
#define IPH_PT0H 0x02U

/* P_SW2 (0xBA) masks */
#define P_SW2_EAXFR 0x80U

/* AUXINTIF (0xEF) masks */
#define AUXINTIF_INT4IF 0x40U
#define AUXINTIF_INT3IF 0x20U
#define AUXINTIF_INT2IF 0x10U
#define AUXINTIF_T4IF   0x04U
#define AUXINTIF_T3IF   0x02U
#define AUXINTIF_T2IF   0x01U

/* ADC_CONTR (0xBC) masks */
#define ADC_CONTR_POWER 0x80U
#define ADC_CONTR_START 0x40U
#define ADC_CONTR_FLAG  0x20U
#define ADC_CONTR_CH_MASK 0x0FU

/* ADCCFG (0xDE) masks: bit 5 RESFMT=1 selects right-aligned 10-bit result */
#define ADCCFG_RESFMT     0x20U
#define ADCCFG_SPEED_SLOW 0x0FU

/* HU-058D ADC channel numbers */
#define HU058_ADC_CH_NTC 6U /* P1.6 / ADC6 */
#define HU058_ADC_CH_LDR 7U /* P1.7 / ADC7 */

#endif /* HU058_STC8G_H */
