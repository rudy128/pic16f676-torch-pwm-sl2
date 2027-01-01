/**
 * @file torch_ctrl.c
 * @brief Core torch PWM, button debounce, mode toggle, and battery protection
 *        state machine for CONTROL CIRCUIT SL-II (PIC16F676).
 *
 * Module-private static state enables direct 1-instruction RAM addressing on
 * PIC16F676 while complying strictly with NASA JPL Power of 10 rules.
 */

#include "torch_ctrl.h"
#include "config.h"

/* Startup settle ticks (100 ms = 6.4x RC tau of 47 uF / 333 ohm divider)
 * to let Pin 10 capacitor charge & debouncer prime before sampling ADC/lamp */
#define STARTUP_SETTLE_TICKS    10U

/* =========================================================================
 * Module-Private Static State (11 bytes SRAM total — NASA Rules 3 & 6)
 * ========================================================================= */
static uint8_t g_db_cnt0 = 0U;
static uint8_t g_db_cnt1 = 0U;
static uint8_t g_db_stable = 0U;

static uint16_t g_adc_accum = 0U;         /* 4x fixed-point IIR accumulator */

static uint8_t g_flags = 0U;
static uint8_t g_bat_state = BAT_STATE_OK;
static uint8_t g_bat_debounce_ticks = 0U;
static uint8_t g_adc_fault_count = 0U;
static uint8_t g_startup_ticks = 0U;

static uint8_t g_out_pwm_duty = PWM_DUTY_OFF;
static uint8_t g_out_led_mask = 0x00U;

/* =========================================================================
 * Module-Private Static Helpers (Zero Pointer Indirection — NASA Rule 9)
 * ========================================================================= */

static void debounce_update(uint8_t raw_inputs) {
    uint8_t masked_raw = (uint8_t)(raw_inputs & PORTA_ACTIVE_INPUT_MASK);
    uint8_t delta = (uint8_t)(masked_raw ^ g_db_stable);
    uint8_t matured = 0U;

    g_db_cnt1 = (uint8_t)((g_db_cnt1 ^ g_db_cnt0) & delta);
    g_db_cnt0 = (uint8_t)((uint8_t)(~g_db_cnt0) & delta);
    matured = (uint8_t)(delta & (uint8_t)(~g_db_cnt0) & (uint8_t)(~g_db_cnt1));
    g_db_stable = (uint8_t)(g_db_stable ^ matured);
}

static void bat_step_transition(uint8_t limit, uint8_t next_state) {
    if (g_bat_debounce_ticks < limit) {
        g_bat_debounce_ticks++;
    }
    if (g_bat_debounce_ticks >= limit) {
        g_bat_state = next_state;
        g_bat_debounce_ticks = 0U;
    }
}

static void battery_update_state(void) {
    uint16_t adc = (uint16_t)(g_adc_accum >> 2U);

    switch (g_bat_state) {
        case BAT_STATE_OK:
            if (adc <= ADC_THRESH_CUTOFF) {
                bat_step_transition(BAT_CUTOFF_DEBOUNCE_TICKS, BAT_STATE_CUTOFF);
            } else if (adc <= ADC_THRESH_LOW_WARN) {
                bat_step_transition(BAT_LOW_DEBOUNCE_TICKS, BAT_STATE_LOW);
            } else {
                g_bat_debounce_ticks = 0U;
            }
            break;

        case BAT_STATE_LOW:
            if (adc <= ADC_THRESH_CUTOFF) {
                bat_step_transition(BAT_CUTOFF_DEBOUNCE_TICKS, BAT_STATE_CUTOFF);
            } else if (adc >= ADC_THRESH_LOW_RECOVER) {
                bat_step_transition(BAT_RECOVER_DEBOUNCE_TICKS, BAT_STATE_OK);
            } else {
                g_bat_debounce_ticks = 0U;
            }
            break;

        case BAT_STATE_CUTOFF:
            /* Latched shutdown: stays OFF until main switch is cycled OFF -> ON */
            g_bat_debounce_ticks = 0U;
            break;

        case BAT_STATE_FAULT:
        default:
            g_bat_state = BAT_STATE_FAULT;
            g_bat_debounce_ticks = 0U;
            break;
    }
}

static void battery_update(uint16_t adc_sample, uint8_t adc_ok) {
    uint16_t clamped = adc_sample;

    if (adc_ok == 0U) {
        if (g_adc_fault_count < ADC_FAULT_LIMIT) {
            g_adc_fault_count++;
        }
        if (g_adc_fault_count >= ADC_FAULT_LIMIT) {
            g_bat_state = BAT_STATE_FAULT;
        }
        return;
    }

    g_adc_fault_count = 0U;
    if (clamped > ADC_MAX_VALUE) {
        clamped = ADC_MAX_VALUE;
    }

    /* Zero-deadband Q2 IIR filter: accum = accum - (accum >> 2) + sample */
    if ((g_flags & CTRL_FLAG_ADC_INIT) == 0U) {
        g_adc_accum = (uint16_t)(clamped << 2U);
        g_flags = (uint8_t)(g_flags | CTRL_FLAG_ADC_INIT);
        if (clamped <= ADC_THRESH_CUTOFF) {
            g_bat_state = BAT_STATE_CUTOFF;
            return;
        }
    } else {
        uint16_t decay = (uint16_t)(g_adc_accum >> 2U);
        g_adc_accum = (uint16_t)((g_adc_accum - decay) + clamped);
    }

    battery_update_state();
}

static uint8_t select_brightness_duty(void) {
    if ((g_db_stable & PIN_RA4_DIM1_MASK) != 0U) {
        return PWM_DUTY_DIM1;   /* 50% (Pin 3 / RA4 — priority over DIM2) */
    }
    if ((g_db_stable & PIN_RA5_DIM2_MASK) != 0U) {
        return PWM_DUTY_DIM2;   /* 25% (Pin 2 / RA5) */
    }
    return PWM_DUTY_NORMAL;     /* 100% when neither DIM1 nor DIM2 connected */
}

static uint8_t compute_led_mask(void) {
    uint8_t leds = 0x00U;
    uint8_t dim_active = 0U;

    /* Steady LOW BTY LED on low/cutoff/fault — zero blinking */
    if (g_bat_state != BAT_STATE_OK) {
        leds = (uint8_t)(leds | PIN_RC1_LOW_BTY_LED_MASK);
    }

    dim_active = (uint8_t)(g_db_stable & (PIN_RA4_DIM1_MASK | PIN_RA5_DIM2_MASK));
    if (dim_active != 0U) {
        leds = (uint8_t)(leds | PIN_RC2_FUNC_LED_MASK);
    }

    return (uint8_t)(leds & PORTC_LED_ALLOWED_MASK);
}

/* =========================================================================
 * Public Controller API
 * ========================================================================= */

void torch_ctrl_init(void) {
    g_db_cnt0 = 0U;
    g_db_cnt1 = 0U;
    g_db_stable = 0U;
    g_adc_accum = 0U;
    g_flags = 0U;
    g_bat_state = BAT_STATE_OK;
    g_bat_debounce_ticks = 0U;
    g_adc_fault_count = 0U;
    g_startup_ticks = 0U;
    g_out_pwm_duty = PWM_DUTY_OFF;
    g_out_led_mask = 0x00U;
}

void torch_ctrl_step_10ms(uint8_t raw_inputs, uint16_t adc_sample, uint8_t adc_ok) {
    uint8_t duty = PWM_DUTY_OFF;

    debounce_update(raw_inputs);

    /* Hold lamp OFF during initial 100 ms settle while 47 uF cap & debouncer prime */
    if (g_startup_ticks < STARTUP_SETTLE_TICKS) {
        g_startup_ticks++;
        g_out_pwm_duty = PWM_DUTY_OFF;
        g_out_led_mask = 0x00U;
        g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_FAILSAFE));
        return;
    }

    battery_update(adc_sample, adc_ok);

    /* Highest priority: battery cutoff (<= 10.0 V) or hardware fault -> 0% PWM */
    if ((g_bat_state == BAT_STATE_CUTOFF) || (g_bat_state == BAT_STATE_FAULT)) {
        g_out_pwm_duty = PWM_DUTY_OFF;
        g_out_led_mask = compute_led_mask();
        g_flags = (uint8_t)(g_flags | CTRL_FLAG_FAILSAFE);
        return;
    }

    g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_FAILSAFE));
    duty = select_brightness_duty();

    if (duty > PWM_TOTAL_STEPS) {
        duty = PWM_DUTY_OFF;
    }

    g_out_pwm_duty = duty;
    g_out_led_mask = compute_led_mask();
}

uint8_t torch_ctrl_get_pwm_duty(void) {
    return g_out_pwm_duty;
}

uint8_t torch_ctrl_get_led_mask(void) {
    return g_out_led_mask;
}

uint8_t torch_ctrl_is_failsafe_off(void) {
    return ((g_flags & CTRL_FLAG_FAILSAFE) != 0U) ? 1U : 0U;
}

uint8_t torch_ctrl_get_bat_state(void) {
    return g_bat_state;
}

uint8_t torch_ctrl_get_flags(void) {
    return g_flags;
}
