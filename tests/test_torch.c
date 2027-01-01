/**
 * @file test_torch.c
 * @brief Host-side unit & hardware-simulation test suite for CONTROL CIRCUIT SL-II.
 *
 * Verifies 1 kHz PWM duty cycles (0%, 25%, 50%, 100%), DIM1 > DIM2 priority,
 * disabled Pins 11/12/13 (zero flashing/blinking), 10.5 V steady low-battery
 * warning, 10.0 V latched cutoff (stays OFF even while recharging until switch
 * OFF -> ON), 100 ms RC settle, fail-safe ADC fault handling, and PORTC PWM.
 */

#include <stdio.h>
#include <stdint.h>

#include "config.h"
#include "pic16f676_hal.h"
#include "torch_ctrl.h"

#define ADC_14V4    VBAT_MV_TO_ADC(14400UL)
#define ADC_12V0    VBAT_MV_TO_ADC(12000UL)
#define ADC_10V9    VBAT_MV_TO_ADC(10900UL)
#define ADC_10V5    VBAT_MV_TO_ADC(10500UL)
#define ADC_10V2    VBAT_MV_TO_ADC(10200UL)
#define ADC_10V0    VBAT_MV_TO_ADC(10000UL)
#define ADC_9V7     VBAT_MV_TO_ADC(9700UL)

static uint16_t g_tests_run = 0U;
static uint16_t g_tests_failed = 0U;

static void check_eq(uint32_t actual, uint32_t expected, const char *label) {
    g_tests_run++;
    if (actual != expected) {
        g_tests_failed++;
        printf("FAIL [%s]: expected %lu, got %lu\n",
               label, (unsigned long)expected, (unsigned long)actual);
    }
}

static void advance_ticks(uint16_t count,
                          uint8_t inputs,
                          uint16_t adc_val,
                          uint8_t adc_ok) {
    uint16_t i = 0U;
    for (i = 0U; i < count; i++) {
        torch_ctrl_step_10ms(inputs, adc_val, adc_ok);
    }
}

static void test_brightness_and_priority(void) {
    torch_ctrl_init();

    /* During 100 ms startup settle (10 ticks), lamp must stay 0% even if RC cap is at 0 V */
    advance_ticks(10U, 0x00U, 0U, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "startup_settle_off");

    /* Neither DIM1 nor DIM2 connected -> 100% (20/20), cap settled at 12 V */
    advance_ticks(2U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "normal_100pct");
    check_eq(torch_ctrl_get_led_mask(), 0x00U, "normal_leds_off");

    /* DIM1 (Pin 3 / RA4) connected -> 50% (2/4) after 40 ms debounce */
    advance_ticks(4U, PIN_RA4_DIM1_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "dim1_50pct");
    check_eq(torch_ctrl_get_pwm_duty(), 2U, "dim1_exact_2_of_4_steps");
    check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "dim1_func_led_on");

    /* DIM2 (Pin 2 / RA5) connected -> 25% (5/20) after 40 ms debounce */
    advance_ticks(4U, PIN_RA5_DIM2_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM2, "dim2_25pct");
    check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "dim2_func_led_on");

    /* Both DIM1 and DIM2 simultaneously -> DIM1 has priority -> 50% */
    advance_ticks(4U, (uint8_t)(PIN_RA4_DIM1_MASK | PIN_RA5_DIM2_MASK), ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "dim1_priority_over_dim2");

    /* Release both -> back to 100% */
    advance_ticks(4U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "return_to_100pct");
}

static void test_startup_in_dim2_no_flash(void) {
    torch_ctrl_init();

    /* Power on with DIM2 already selected: stays 0% during 100 ms settle, then straight to 25% */
    advance_ticks(10U, PIN_RA5_DIM2_MASK, 0U, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "dim2_boot_settle_off");

    advance_ticks(1U, PIN_RA5_DIM2_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM2, "dim2_boot_direct_25pct");
}

static void test_disabled_pins_and_debounce(void) {
    uint8_t disabled_all = (uint8_t)(PIN_RA0_DISABLED_MASK |
                                     PIN_RA1_DISABLED_MASK |
                                     PIN_RA2_DISABLED_MASK);
    uint16_t t = 0U;

    torch_ctrl_init();
    advance_ticks(12U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "initial_100pct");

    /* 2-tick glitch on DIM-1 must be ignored by 40 ms debouncer */
    advance_ticks(2U, PIN_RA4_DIM1_MASK, ADC_12V0, 1U);
    advance_ticks(2U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "dim1_glitch_ignored");

    /* Pulling Pins 11, 12, 13 LOW (singly or together) must have ZERO effect and ZERO flicker */
    for (t = 0U; t < 200U; t++) {
        torch_ctrl_step_10ms(disabled_all, ADC_12V0, 1U);
        check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "disabled_pins_keep_100pct");
        check_eq(torch_ctrl_get_led_mask(), 0x00U, "disabled_pins_leds_off");
    }

    /* Even with DIM-1 active, Pins 11/12/13 must not flash or toggle lamp OFF */
    advance_ticks(4U, (uint8_t)(PIN_RA4_DIM1_MASK | disabled_all), ADC_12V0, 1U);
    for (t = 0U; t < 100U; t++) {
        torch_ctrl_step_10ms((uint8_t)(PIN_RA4_DIM1_MASK | disabled_all), ADC_12V0, 1U);
        check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "disabled_pins_keep_50pct");
        check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "disabled_pins_steady_func_led");
    }
}

static void test_battery_low_cutoff_and_hysteresis(void) {
    /* Verify exact integer threshold calculations */
    check_eq(ADC_THRESH_LOW_WARN, 717U, "adc_10v5_threshold");
    check_eq(ADC_THRESH_CUTOFF, 683U, "adc_10v0_threshold");

    torch_ctrl_init();
    advance_ticks(12U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "bat_ok_at_12v");

    /* Drop to 10.5 V -> LOW BTY LED ON after filter + 500 ms debounce; lamp stays ON */
    advance_ticks(70U, 0x00U, ADC_10V5, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_LOW, "bat_low_at_10v5");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_still_on_at_10v5");
    check_eq((uint32_t)(torch_ctrl_get_led_mask() & PIN_RC1_LOW_BTY_LED_MASK),
             (uint32_t)PIN_RC1_LOW_BTY_LED_MASK, "low_bty_led_on");

    /* At 10.2 V lamp must still stay ON (cutoff is 10.0 V) */
    advance_ticks(70U, 0x00U, ADC_10V2, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_LOW, "bat_still_low_at_10v2");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_still_on_at_10v2");

    /* Recover to 10.9 V (> 10.8 V hysteresis) -> clears LOW BTY LED */
    advance_ticks(120U, 0x00U, ADC_10V9, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "bat_recovers_above_10v8");

    /* Drop to 10.0 V (3.33 V at divider) -> CUTOFF! Lamp forced 0% PWM, LOW BTY steady ON */
    advance_ticks(80U, 0x00U, ADC_10V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "bat_cutoff_at_10v0");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_off_at_cutoff");
    check_eq(torch_ctrl_is_failsafe_off(), 1U, "failsafe_flag_at_cutoff");

    /* Verify LOW BTY LED stays STEADY ON (no blinking) during cutoff */
    {
        uint8_t k = 0U;
        for (k = 0U; k < 60U; k++) {
            torch_ctrl_step_10ms(0x00U, ADC_10V0, 1U);
            check_eq((uint32_t)(torch_ctrl_get_led_mask() & PIN_RC1_LOW_BTY_LED_MASK),
                     (uint32_t)PIN_RC1_LOW_BTY_LED_MASK, "cutoff_low_bty_steady_no_blink");
        }
    }

    /* Load-disconnect rebound to 10.9 V must stay latched OFF */
    advance_ticks(150U, 0x00U, ADC_10V9, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "cutoff_latched_at_10v9_rebound");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_stays_off_during_rebound");

    /* Recharging up to 14.4 V must NOT turn lamp back on automatically */
    advance_ticks(200U, 0x00U, ADC_14V4, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "cutoff_latched_while_recharging_14v4");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_stays_off_while_recharging");

    /* Power-cycle reset (main switch OFF -> ON) with charged battery resumes lamp */
    torch_ctrl_init();
    advance_ticks(12U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "power_cycle_resets_cutoff");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_resumes_after_power_cycle");
}

static void test_dead_battery_on_boot_and_adc_fault(void) {
    /* Boot with resting battery already at 9.7 V -> after 100 ms settle, never strikes lamp */
    torch_ctrl_init();
    advance_ticks(12U, 0x00U, ADC_9V7, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "dead_boot_immediate_cutoff");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "dead_boot_lamp_off");

    /* Boot healthy, then inject 5 consecutive ADC timeouts -> BAT_STATE_FAULT */
    torch_ctrl_init();
    advance_ticks(12U, 0x00U, ADC_12V0, 1U);
    advance_ticks(ADC_FAULT_LIMIT, 0x00U, 0U, 0U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_FAULT, "adc_fault_state");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "adc_fault_lamp_off");
    check_eq(torch_ctrl_is_failsafe_off(), 1U, "adc_fault_failsafe");
}

static void test_hal_pwm_waveform_and_portc_safety(void) {
    static const uint8_t duties[4] = {
        PWM_DUTY_OFF, PWM_DUTY_DIM2, PWM_DUTY_DIM1, PWM_DUTY_NORMAL
    };
    uint8_t d = 0U;

    hal_init();
    /* Try passing forbidden bits (RC3, RC4, RC5) into hal_set_leds -> must be masked out */
    hal_set_leds(0xFFU);

    for (d = 0U; d < 4U; d++) {
        uint8_t period = 0U;
        uint8_t tick_seen = 0U;

        hal_set_pwm_duty(duties[d]);
        for (period = 0U; period < PWM_PERIODS_PER_SYS_TICK; period++) {
            uint8_t step = 0U;
            uint8_t high_count = 0U;

            for (step = 0U; step < PWM_TOTAL_STEPS; step++) {
                uint8_t portc = 0U;
                hal_pwm_isr_tick();
                portc = hal_mock_get_portc();

                /* RC3 (bit 3) and RC4 (bit 4) are tied to GND -> MUST ALWAYS BE 0 */
                check_eq((uint32_t)(portc & (PIN_RC3_GND_INPUT_MASK | PIN_RC4_GND_INPUT_MASK)),
                         0U, "rc3_rc4_never_high");

                if ((portc & PIN_RC5_PWM_OUT_MASK) != 0U) {
                    high_count++;
                }
                if (hal_consume_tick_10ms() != 0U) {
                    tick_seen++;
                }
            }
            check_eq(high_count, duties[d], "exact_pwm_duty_ticks");
        }
        check_eq(tick_seen, 1U, "exact_one_10ms_tick_per_10_pwm_periods");
    }

    /* Defensive NULL check (NASA Rule 5 & 7) */
    check_eq((uint32_t)hal_adc_read_vbat((uint16_t *)0), (uint32_t)HAL_ERR_PARAM,
             "null_adc_rejected");
}

int main(void) {
    test_brightness_and_priority();
    test_startup_in_dim2_no_flash();
    test_disabled_pins_and_debounce();
    test_battery_low_cutoff_and_hysteresis();
    test_dead_battery_on_boot_and_adc_fault();
    test_hal_pwm_waveform_and_portc_safety();

    printf("SL-II PIC16F676 Test Suite: %u checks run, %u failed\n",
           (unsigned int)g_tests_run, (unsigned int)g_tests_failed);
    return (g_tests_failed == 0U) ? 0 : 1;
}
