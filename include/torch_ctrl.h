/**
 * @file torch_ctrl.h
 * @brief Statically allocated torch PWM, mode toggle/trigger, and battery
 *        protection controller for CONTROL CIRCUIT SL-II (PIC16F676).
 *
 * All state is module-private and statically allocated (NASA Rules 3, 6, 9),
 * eliminating indirect FSR pointer overhead to fit cleanly inside PIC16F676's
 * 64-byte SRAM and 1024-word Flash limits.
 */

#ifndef SL2_TORCH_CTRL_H
#define SL2_TORCH_CTRL_H

#include <stdint.h>

/* Battery health and protection state values (stored in uint8_t) */
#define BAT_STATE_OK        0U  /* Voltage normal (> 10.8 V) */
#define BAT_STATE_LOW       1U  /* Low battery warning (<= 10.8 V, > 10.5 V) */
#define BAT_STATE_CUTOFF    2U  /* Deep discharge cutoff (<= 10.5 V): Lamp OFF */
#define BAT_STATE_FAULT     3U  /* ADC hardware fault fail-safe: Lamp OFF */

/* Packed single-bit state flags (8 flags in 1 byte of PIC16F676 SRAM) */
#define CTRL_FLAG_ADC_INIT  0x01U
#define CTRL_FLAG_LAMP_EN   0x02U
#define CTRL_FLAG_FLASH_ACT 0x04U
#define CTRL_FLAG_FLASH_ON  0x08U
#define CTRL_FLAG_TIMER_ACT 0x10U
#define CTRL_FLAG_TIMER_EXP 0x20U
#define CTRL_FLAG_BLINK_ON  0x40U
#define CTRL_FLAG_FAILSAFE  0x80U

/**
 * @brief Initialize internal controller state to safe power-on defaults.
 */
void torch_ctrl_init(void);

/**
 * @brief Advance the torch controller by one 10 ms tick.
 *
 * @param[in] raw_inputs  Active-HIGH PORTA input bitmask from HAL.
 * @param[in] adc_sample  10-bit ADC sample from AN4 (0..1023).
 * @param[in] adc_ok      1U if ADC sample is valid, 0U on ADC timeout/error.
 */
void torch_ctrl_step_10ms(uint8_t raw_inputs, uint16_t adc_sample, uint8_t adc_ok);

/** @brief Computed PWM duty cycle in steps (0..PWM_TOTAL_STEPS). */
uint8_t torch_ctrl_get_pwm_duty(void);

/** @brief Computed LED bitmask (masked to PIN_RC1_LOW_BTY_LED_MASK | PIN_RC2_FUNC_LED_MASK). */
uint8_t torch_ctrl_get_led_mask(void);

/** @brief Returns 1U if lamp must be forced OFF immediately (cutoff/fault), else 0U. */
uint8_t torch_ctrl_is_failsafe_off(void);

/** @brief Current battery state (BAT_STATE_*). */
uint8_t torch_ctrl_get_bat_state(void);

/** @brief Packed CTRL_FLAG_* status bits. */
uint8_t torch_ctrl_get_flags(void);

#endif /* SL2_TORCH_CTRL_H */
