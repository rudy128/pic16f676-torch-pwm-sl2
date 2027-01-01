/**
 * @file main.c
 * @brief Firmware entry point, PIC16F676 configuration bits, Timer1 PWM ISR,
 *        and deterministic 10 ms control superloop for CONTROL CIRCUIT SL-II.
 *
 * Target MCU: Microchip PIC16F676 (DS40039E)
 * Compiler:   Microchip MPLAB XC8 (C99 mode, -mcpu=16F676)
 */

#include "config.h"
#include "pic16f676_hal.h"
#include "torch_ctrl.h"

#ifdef __XC8
#include <xc.h>

/* =========================================================================
 * PIC16F676 Configuration Word (Address 2007h — DS40039E Register 9-1)
 *   - INTRCIO: Internal 4 MHz RC oscillator; RA4 & RA5 free as digital I/O
 *   - WDTE=ON: Watchdog Timer enabled (kicked only in main superloop)
 *   - PWRTE=ON: 72 ms Power-up Timer enabled for 7805 rail stabilization
 *   - MCLRE=OFF: REQUIRED — Pin 4 (RA3/MCLR) has a 10K pull-down to GND
 *   - BOREN=ON: Brown-out Detect enabled
 * ========================================================================= */
#pragma config FOSC  = INTRCIO
#pragma config WDTE  = ON
#pragma config PWRTE = ON
#pragma config MCLRE = OFF
#pragma config BOREN = ON
#pragma config CP    = OFF
#pragma config CPD   = OFF

/**
 * @brief Timer1 500 us interrupt service routine driving 100 Hz software PWM.
 */
void __interrupt() isr(void) {
    if (((PIR1 & 0x01U) != 0U) && ((PIE1 & 0x01U) != 0U)) {
        /* Stop Timer1 briefly while reloading 16-bit counter to avoid rollover glitch */
        T1CON = 0x00U;
        TMR1H = TMR1_RELOAD_HIGH;
        TMR1L = TMR1_RELOAD_LOW;
        T1CON = 0x01U;

        /* Clear TMR1IF */
        PIR1 = (uint8_t)(PIR1 & (uint8_t)(~0x01U));

        hal_pwm_isr_tick();
    }
}
#endif /* __XC8 */

#if (SL2_PWM_ONLY_MODE == 0U)
/**
 * @brief Execute one 10 ms control iteration (read inputs, read ADC, update PWM/LEDs).
 */
static void run_control_tick(void) {
    uint8_t raw_inputs = hal_read_active_inputs();
    uint16_t adc_sample = 0U;
    hal_status_t adc_status = hal_adc_read_vbat(&adc_sample);
    uint8_t adc_ok = (adc_status == HAL_OK) ? 1U : 0U;

    torch_ctrl_step_10ms(raw_inputs, adc_sample, adc_ok);

    if (torch_ctrl_is_failsafe_off() != 0U) {
        hal_force_failsafe_off(torch_ctrl_get_led_mask());
    } else {
        hal_set_pwm_duty(torch_ctrl_get_pwm_duty());
        hal_set_leds(torch_ctrl_get_led_mask());
    }
}
#endif /* SL2_PWM_ONLY_MODE == 0U */

#ifdef __XC8
void main(void) {
#else
int main(void) {
#endif
    hal_init();
#if (SL2_PWM_ONLY_MODE != 0U)
    /* Bring-up mode: constant 50% PWM on Pin 5 (RC5), inputs & ADC ignored */
    hal_set_leds(0x00U);
    hal_set_pwm_duty(PWM_DUTY_HALF);
    hal_start_timer_pwm();

    /* Single top-level embedded superloop (NASA Rule 2 exception) */
    for (;;) {
        if (hal_consume_tick_10ms() != 0U) {
            hal_set_pwm_duty(PWM_DUTY_HALF);
            hal_watchdog_clear();
        }
    }
#else
    torch_ctrl_init();
    hal_start_timer_pwm();

    /* Single top-level embedded superloop (NASA Rule 2 exception) */
    for (;;) {
        if (hal_consume_tick_10ms() != 0U) {
            run_control_tick();
            hal_watchdog_clear();
        }
    }
#endif
}
