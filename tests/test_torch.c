/**
 * @file test_torch.c
 * @brief Host-side unit & hardware-simulation test suite for CONTROL CIRCUIT SL-II.
 *
 * Verifies PWM duty cycles (0%, 25%, 75%, 100%), DIM1 > DIM2 priority,
 * toggle/trigger buttons with bounce rejection, 10.8 V low-battery warning,
 * 9.5 V latched deep-discharge cutoff (power-cycle reset), fail-safe ADC fault
 * handling, and bit-level PORTC software-PWM output (including RC3/RC4 safety).
 */

#include <stdio.h>
#include <stdint.h>

#include "config.h"
#include "pic16f676_hal.h"
#include "torch_ctrl.h"

#define ADC_12V0    VBAT_MV_TO_ADC(12000UL)
#define ADC_11V2    VBAT_MV_TO_ADC(11200UL)
#define ADC_10V8    VBAT_MV_TO_ADC(10800UL)
#define ADC_10V5    VBAT_MV_TO_ADC(10500UL)
#define ADC_9V5     VBAT_MV_TO_ADC(9500UL)
#define ADC_9V2     VBAT_MV_TO_ADC(9200UL)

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

    /* During 50 ms startup settle (5 ticks), lamp must stay 0% */
    advance_ticks(5U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "startup_settle_off");

    /* Neither DIM1 nor DIM2 connected -> 100% (20/20) */
    advance_ticks(5U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "normal_100pct");
    check_eq(torch_ctrl_get_led_mask(), 0x00U, "normal_leds_off");

    /* DIM1 connected -> 75% (15/20) after 40 ms debounce */
    advance_ticks(4U, PIN_RA5_DIM1_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "dim1_75pct");
    check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "dim1_func_led_on");

    /* DIM2 connected -> 25% (5/20) after 40 ms debounce */
    advance_ticks(4U, PIN_RA4_DIM2_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM2, "dim2_25pct");
    check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "dim2_func_led_on");

    /* Both DIM1 and DIM2 simultaneously -> DIM1 has priority -> 75% */
    advance_ticks(4U, (uint8_t)(PIN_RA5_DIM1_MASK | PIN_RA4_DIM2_MASK), ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "dim1_priority_over_dim2");

    /* Release both -> back to 100% */
    advance_ticks(4U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "return_to_100pct");
}

static void test_startup_in_dim2_no_flash(void) {
    torch_ctrl_init();

    /* Power on with DIM2 already selected: stays 0% during settle, then straight to 25% */
    advance_ticks(5U, PIN_RA4_DIM2_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "dim2_boot_settle_off");

    advance_ticks(1U, PIN_RA4_DIM2_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM2, "dim2_boot_direct_25pct");
}

static void test_toggle_buttons_and_bounce(void) {
    torch_ctrl_init();
    advance_ticks(6U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "btn_initial_on");

    /* 2-tick glitch on REMOTE must be ignored by 40 ms debouncer */
    advance_ticks(2U, PIN_RA0_REMOTE_MASK, ADC_12V0, 1U);
    advance_ticks(2U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "remote_glitch_ignored");

    /* Valid 40 ms REMOTE press -> toggles lamp OFF */
    advance_ticks(4U, PIN_RA0_REMOTE_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "remote_toggle_off");

    /* Release REMOTE for 40 ms, then press again -> toggles lamp ON */
    advance_ticks(4U, 0x00U, ADC_12V0, 1U);
    advance_ticks(4U, PIN_RA0_REMOTE_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "remote_toggle_on");
    advance_ticks(4U, 0x00U, ADC_12V0, 1U);

    /* Press FLASH with DIM1 active -> alternates 75% and 0% every 25 ticks */
    advance_ticks(4U, (uint8_t)(PIN_RA1_FLASH_MASK | PIN_RA5_DIM1_MASK), ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "flash_starts_on_75pct");
    advance_ticks(FLASH_HALF_PERIOD_TICKS, PIN_RA5_DIM1_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "flash_half_cycle_off");
    advance_ticks(FLASH_HALF_PERIOD_TICKS, PIN_RA5_DIM1_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_DIM1, "flash_next_cycle_75pct");
}

static void test_timer_mode_expiry(void) {
    uint32_t total_timer_ticks = (uint32_t)TIMER_DURATION_SECONDS * (uint32_t)TICKS_PER_SECOND;
    uint32_t t = 0U;

    torch_ctrl_init();
    advance_ticks(6U, 0x00U, ADC_12V0, 1U);

    /* Trigger TIMER mode */
    advance_ticks(4U, PIN_RA2_TIMER_MASK, ADC_12V0, 1U);
    check_eq((uint32_t)(torch_ctrl_get_flags() & CTRL_FLAG_TIMER_ACT),
             (uint32_t)CTRL_FLAG_TIMER_ACT, "timer_active");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "timer_running_on");
    check_eq(torch_ctrl_get_led_mask(), PIN_RC2_FUNC_LED_MASK, "timer_func_led_on");

    /* Run until 1 tick before expiration */
    for (t = 1U; t < (total_timer_ticks - 1U); t++) {
        torch_ctrl_step_10ms(0x00U, ADC_12V0, 1U);
    }
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "timer_still_on_before_end");

    /* Final tick expires timer and forces lamp OFF */
    torch_ctrl_step_10ms(0x00U, ADC_12V0, 1U);
    check_eq((uint32_t)(torch_ctrl_get_flags() & CTRL_FLAG_TIMER_EXP),
             (uint32_t)CTRL_FLAG_TIMER_EXP, "timer_expired_flag");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "timer_expired_lamp_off");

    /* Pressing REMOTE re-enables lamp and clears timer_expired */
    advance_ticks(4U, PIN_RA0_REMOTE_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "timer_re_enabled_by_remote");
}

static void test_battery_low_cutoff_and_hysteresis(void) {
    /* Verify exact integer threshold calculations */
    check_eq(ADC_THRESH_LOW_WARN, 737U, "adc_10v8_threshold");
    check_eq(ADC_THRESH_CUTOFF, 649U, "adc_9v5_threshold");

    torch_ctrl_init();
    advance_ticks(10U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "bat_ok_at_12v");

    /* Drop to 10.8 V -> LOW BTY LED ON after filter + 500 ms debounce; lamp stays ON */
    advance_ticks(70U, 0x00U, ADC_10V8, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_LOW, "bat_low_at_10v8");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_still_on_at_10v8");
    check_eq((uint32_t)(torch_ctrl_get_led_mask() & PIN_RC1_LOW_BTY_LED_MASK),
             (uint32_t)PIN_RC1_LOW_BTY_LED_MASK, "low_bty_led_on");

    /* At 10.5 V lamp must still stay ON (cutoff is now 9.5 V) */
    advance_ticks(70U, 0x00U, ADC_10V5, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_LOW, "bat_still_low_at_10v5");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_still_on_at_10v5");

    /* Recover to 11.2 V (> 11.1 V hysteresis) -> clears LOW BTY LED */
    advance_ticks(120U, 0x00U, ADC_11V2, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "bat_recovers_above_11v1");

    /* Drop to 9.5 V (3.17 V at divider) -> CUTOFF! Lamp forced 0% PWM */
    advance_ticks(80U, 0x00U, ADC_9V5, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "bat_cutoff_at_9v5");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_off_at_cutoff");
    check_eq(torch_ctrl_is_failsafe_off(), 1U, "failsafe_flag_at_cutoff");

    /* Load-disconnect rebound to 10.5 V must stay latched OFF */
    advance_ticks(150U, 0x00U, ADC_10V5, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "cutoff_latched_at_10v5_rebound");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_stays_off_during_rebound");

    /* Even full recovery to 12.0 V + REMOTE press must NOT auto-restart */
    advance_ticks(200U, 0x00U, ADC_12V0, 1U);
    advance_ticks(4U, PIN_RA0_REMOTE_MASK, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "cutoff_latched_at_12v0");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "lamp_stays_off_until_power_cycle");

    /* Power-cycle reset (main switch OFF -> ON) with charged battery resumes lamp */
    torch_ctrl_init();
    advance_ticks(10U, 0x00U, ADC_12V0, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_OK, "power_cycle_resets_cutoff");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_NORMAL, "lamp_resumes_after_power_cycle");
}

static void test_dead_battery_on_boot_and_adc_fault(void) {
    /* Boot with resting battery already at 9.2 V -> never strikes lamp */
    torch_ctrl_init();
    advance_ticks(10U, 0x00U, ADC_9V2, 1U);
    check_eq(torch_ctrl_get_bat_state(), BAT_STATE_CUTOFF, "dead_boot_immediate_cutoff");
    check_eq(torch_ctrl_get_pwm_duty(), PWM_DUTY_OFF, "dead_boot_lamp_off");

    /* Boot healthy, then inject 5 consecutive ADC timeouts -> BAT_STATE_FAULT */
    torch_ctrl_init();
    advance_ticks(8U, 0x00U, ADC_12V0, 1U);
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
        uint8_t step = 0U;
        uint8_t high_count = 0U;
        uint8_t tick_seen = 0U;

        hal_set_pwm_duty(duties[d]);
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
        check_eq(tick_seen, 1U, "exact_one_10ms_tick_per_pwm_period");
    }

    /* Defensive NULL check (NASA Rule 5 & 7) */
    check_eq((uint32_t)hal_adc_read_vbat((uint16_t *)0), (uint32_t)HAL_ERR_PARAM,
             "null_adc_rejected");
}

int main(void) {
    test_brightness_and_priority();
    test_startup_in_dim2_no_flash();
    test_toggle_buttons_and_bounce();
    test_timer_mode_expiry();
    test_battery_low_cutoff_and_hysteresis();
    test_dead_battery_on_boot_and_adc_fault();
    test_hal_pwm_waveform_and_portc_safety();

    printf("SL-II PIC16F676 Test Suite: %u checks run, %u failed\n",
           (unsigned int)g_tests_run, (unsigned int)g_tests_failed);
    return (g_tests_failed == 0U) ? 0 : 1;
}
