/**
 * @file config.h
 * @brief Hardware pinout, PWM settings, battery thresholds, and mode timings
 *        for CONTROL CIRCUIT SL-II (Microchip PIC16F676, DS40039E).
 *
 * All tunable constants live in this single header. Integer-only compile-time
 * math is used throughout (no floating-point arithmetic, no dynamic memory).
 */

#ifndef SL2_CONFIG_H
#define SL2_CONFIG_H

#include <stdint.h>

/* =========================================================================
 * System Clock & Timing (PIC16F676 Internal 4 MHz Oscillator)
 * ========================================================================= */
#define SL2_FOSC_HZ                 4000000UL
#define SL2_FCY_HZ                  (SL2_FOSC_HZ / 4UL) /* 1,000,000 Hz = 1 us/cycle */

/* Timer1 ISR tick = 250 us (4000 Hz) with 1:1 prescaler.
 * 4 PWM slots * 250 us = 1,000 us (1.0 ms) -> 1 kHz PWM output.
 * Each PWM slot = 25% duty cycle resolution:
 *   0 ticks =   0% (OFF)
 *   1 tick  =  25% (DIM-2)
 *   2 ticks =  50% (DIM-1)
 *   4 ticks = 100% (NORMAL)
 * 10 PWM periods * 1.0 ms = 10.0 ms system control tick (100 Hz).
 */
#define PWM_TOTAL_STEPS             4U
#define PWM_TICK_US                 250U
#define PWM_PERIODS_PER_SYS_TICK    10U
#define TMR1_ISR_OVERHEAD_CYCLES    28U
#define TMR1_RELOAD_VALUE           ((uint16_t)(65536UL - (PWM_TICK_US - TMR1_ISR_OVERHEAD_CYCLES)))
#define TMR1_RELOAD_HIGH            ((uint8_t)((TMR1_RELOAD_VALUE >> 8U) & 0xFFU))
#define TMR1_RELOAD_LOW             ((uint8_t)(TMR1_RELOAD_VALUE & 0xFFU))

/* System control loop period = 10 ms (100 Hz, synced to PWM period boundary) */
#define SYS_TICK_MS                 10U
#define TICKS_PER_SECOND            100U

/* =========================================================================
 * Bring-Up Mode Switch
 *   1U = Pure 50% PWM only on Pin 5 (RC5) — inputs & battery ADC deactivated
 *   0U = Full SL-II controller (inputs, dimming modes, battery protection)
 * ========================================================================= */
#ifndef SL2_PWM_ONLY_MODE
#define SL2_PWM_ONLY_MODE           0U
#endif

/* =========================================================================
 * PWM Duty Cycle Targets (in PWM steps out of PWM_TOTAL_STEPS = 4)
 * Priority: Cutoff/Off (0%) > DIM1 (50%) > DIM2 (25%) > NORMAL (100%)
 * ========================================================================= */
#define PWM_DUTY_OFF                0U      /*   0% */
#define PWM_DUTY_DIM2               1U      /*  25% */
#define PWM_DUTY_HALF               2U      /*  50% */
#define PWM_DUTY_DIM1               2U      /*  50% (DIM-1) */
#define PWM_DUTY_NORMAL             4U      /* 100% */

/* =========================================================================
 * PORTA Pin Bitmasks (All Inputs — Active-LOW with Internal Weak Pull-Ups)
 *   Pin 13 = RA0 = Disabled / ignored (kept digital input with WPU to avoid float)
 *   Pin 12 = RA1 = Disabled / ignored (kept digital input with WPU to avoid float)
 *   Pin 11 = RA2 = Disabled / ignored (kept digital input with WPU to avoid float)
 *   Pin  4 = RA3 = MCLR   (10K pull-down to GND -> MCLRE=OFF, unused input)
 *   Pin  3 = RA4 = DIM-1  (selector/button, 50% PWM, priority over DIM-2)
 *   Pin  2 = RA5 = DIM-2  (selector/button, 25% PWM)
 * ========================================================================= */
#define PIN_RA0_DISABLED_MASK       0x01U
#define PIN_RA1_DISABLED_MASK       0x02U
#define PIN_RA2_DISABLED_MASK       0x04U
#define PIN_RA3_UNUSED_MASK         0x08U
#define PIN_RA4_DIM1_MASK           0x10U
#define PIN_RA5_DIM2_MASK           0x20U

/* Weak pull-ups on RA0,1,2,4,5 prevent floating CMOS inputs (excludes RA3) */
#define WPUA_INIT_VALUE             0x37U

/* Active PORTA inputs mask: ONLY DIM-1 (Pin 3) and DIM-2 (Pin 2); Pins 11,12,13 disabled */
#define PORTA_ACTIVE_INPUT_MASK     ((uint8_t)(PIN_RA4_DIM1_MASK | \
                                               PIN_RA5_DIM2_MASK))

/* =========================================================================
 * PORTC Pin Bitmasks
 *   Pin 10 = RC0 / AN4 = Battery Voltage Sense (1K / (1K||1K) = 1/3 divider)
 *   Pin  9 = RC1       = LOW BTY LED (Active-HIGH via 1K)
 *   Pin  8 = RC2       = FUNCTION LED (Active-HIGH via 1K)
 *   Pin  7 = RC3       = Tied directly to GND (MUST remain digital input)
 *   Pin  6 = RC4       = Tied directly to GND (MUST remain digital input)
 *   Pin  5 = RC5       = Lamp PWM Output (Active-HIGH -> BC547 -> BC188 -> IRFZ44N)
 * ========================================================================= */
#define PIN_RC0_VBAT_AN4_MASK       0x01U
#define PIN_RC1_LOW_BTY_LED_MASK    0x02U
#define PIN_RC2_FUNC_LED_MASK       0x04U
#define PIN_RC3_GND_INPUT_MASK      0x08U
#define PIN_RC4_GND_INPUT_MASK      0x10U
#define PIN_RC5_PWM_OUT_MASK        0x20U

#define PORTC_LED_ALLOWED_MASK      ((uint8_t)(PIN_RC1_LOW_BTY_LED_MASK | \
                                               PIN_RC2_FUNC_LED_MASK))

/* TRIS direction masks (1 = Input, 0 = Output) */
#define TRISA_INIT_VALUE            0x3FU   /* RA0..RA5 all inputs */
#define TRISC_INIT_VALUE            0x19U   /* RC0(AN4), RC3(GND), RC4(GND) inputs; RC1, RC2, RC5 outputs */

/* ANSEL: Only AN4 (RC0) configured as analog input (bit 4 = 1, all others digital) */
#define ANSEL_INIT_VALUE            0x10U

/* =========================================================================
 * Battery Voltage Monitoring (10-bit ADC, VREF = VDD = 5.000 V, 1/3 Divider)
 *   V_adc = V_bat * (500 / 1500) = V_bat / 3
 *   ADC_count = round( (V_bat_mV / 3) * 1024 / 5000 )
 *             = (V_bat_mV * 1024 + 7500) / 15000
 * ========================================================================= */
#define VBAT_MV_TO_ADC(mv)          ((uint16_t)((((uint32_t)(mv) * 1024UL) + 7500UL) / 15000UL))

#define VBAT_LOW_WARN_MV            10800UL /* 10.8 V -> 3.60 V -> ADC = 737 -> LOW BTY LED ON */
#define VBAT_LOW_RECOVER_MV         11100UL /* 11.1 V -> 3.70 V -> ADC = 758 -> warning hysteresis clear */
#define VBAT_CUTOFF_MV              9500UL  /*  9.5 V -> 3.17 V -> ADC = 649 -> Latched PWM 0% cutoff */

#define ADC_THRESH_LOW_WARN         VBAT_MV_TO_ADC(VBAT_LOW_WARN_MV)
#define ADC_THRESH_LOW_RECOVER      VBAT_MV_TO_ADC(VBAT_LOW_RECOVER_MV)
#define ADC_THRESH_CUTOFF           VBAT_MV_TO_ADC(VBAT_CUTOFF_MV)

#define ADC_MAX_VALUE               1023U
#define ADC_POLL_MAX_ITERS          100U    /* Bounded wait loop (~22 us conversion << 100 iters) */
#define ADC_FAULT_LIMIT             5U      /* Consecutive ADC timeouts before fail-safe */

/* Battery threshold debounce (in 10 ms ticks) to ignore halogen cold-filament inrush dips */
#define BAT_LOW_DEBOUNCE_TICKS      50U     /* 500 ms */
#define BAT_CUTOFF_DEBOUNCE_TICKS   50U     /* 500 ms */
#define BAT_RECOVER_DEBOUNCE_TICKS  100U    /* 1000 ms */

#endif /* SL2_CONFIG_H */
