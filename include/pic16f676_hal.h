/**
 * @file pic16f676_hal.h
 * @brief Hardware Abstraction Layer for PIC16F676 (CONTROL CIRCUIT SL-II).
 *
 * Isolates all PIC16F676 SFR access so core control logic compiles identically
 * under MPLAB XC8 (target MCU) and strict host GCC (unit & simulation tests).
 */

#ifndef SL2_PIC16F676_HAL_H
#define SL2_PIC16F676_HAL_H

#include <stdint.h>

/**
 * @brief Status return codes for HAL operations (NASA Rule 7).
 */
typedef enum {
    HAL_OK = 0U,
    HAL_ERR_PARAM = 1U,
    HAL_ERR_TIMEOUT = 2U
} hal_status_t;

/**
 * @brief Initialize PIC16F676 peripherals into a deterministic fail-safe state:
 *        - Comparators disabled (CMCON = 0x07)
 *        - Only AN4 (RC0) analog (ANSEL = 0x10)
 *        - RC5 PWM output forced LOW before enabling TRISC output drivers
 *        - RC3 and RC4 kept as digital inputs (tied to GND on PCB)
 *        - PORTA weak pull-ups enabled on RA0, RA1, RA2, RA4, RA5
 *        - WDT prescaler configured (1:32 -> ~576 ms nominal)
 *        - ADC configured on AN4 with FOSC/8 clock (TAD = 2.0 us at 4 MHz)
 *        - Timer1 configured for 500 us ISR ticks (1:1 prescaler)
 */
void hal_init(void);

/**
 * @brief Enable Timer1 peripheral and global interrupts after initialization.
 */
void hal_start_timer_pwm(void);

/**
 * @brief Kick the hardware Watchdog Timer.
 *        Must ONLY be called from the main superloop (never from an ISR).
 */
void hal_watchdog_clear(void);

/**
 * @brief Read active-LOW PORTA inputs and return active-HIGH bitmask.
 *        Bit = 1 means switch/button is closed (pin pulled to GND).
 *        Only bits in PORTA_ACTIVE_INPUT_MASK can ever be set.
 */
uint8_t hal_read_active_inputs(void);

/**
 * @brief Perform one bounded-timeout 10-bit ADC read on AN4 (RC0 / Pin 10).
 *
 * @param[out] out_adc  Pointer to store 10-bit ADC result (0..1023).
 * @return HAL_OK on success, HAL_ERR_PARAM if out_adc is NULL,
 *         HAL_ERR_TIMEOUT if hardware GO/nDONE fails to clear within bound.
 */
hal_status_t hal_adc_read_vbat(uint16_t *out_adc);

/**
 * @brief Set the desired PWM duty cycle (0..PWM_TOTAL_STEPS) for the ISR.
 *        Clamped defensively inside the function.
 */
void hal_set_pwm_duty(uint8_t duty_steps);

/**
 * @brief Set LED output bits (only PIN_RC1_LOW_BTY_LED_MASK and
 *        PIN_RC2_FUNC_LED_MASK are allowed; all other bits are masked out).
 */
void hal_set_leds(uint8_t led_mask);

/**
 * @brief Force immediate fail-safe hardware output (PWM OFF, safe LED state).
 */
void hal_force_failsafe_off(uint8_t led_mask);

/**
 * @brief Poll and atomically clear the 10 ms system tick flag set by Timer1 ISR.
 *
 * @return 1U if a 10 ms tick elapsed since last call, 0U otherwise.
 */
uint8_t hal_consume_tick_10ms(void);

/**
 * @brief Execute one 500 us Timer1 software-PWM tick (called from Timer1 ISR
 *        on PIC16F676, or directly from host unit tests for PWM verification).
 */
void hal_pwm_isr_tick(void);

#ifndef __XC8
/* Host unit-test inspection helpers (never compiled into PIC16F676 firmware) */
uint8_t hal_mock_get_portc(void);
void hal_mock_set_porta_raw(uint8_t porta_raw);
void hal_mock_set_adc_value(uint16_t adc_value, hal_status_t status);
uint8_t hal_mock_get_wdt_clear_count(void);
#endif

#endif /* SL2_PIC16F676_HAL_H */
