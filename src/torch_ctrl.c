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

/* Startup settle ticks (50 ms) to prime debouncer & ADC before striking lamp */
#define STARTUP_SETTLE_TICKS    5U

/* =========================================================================
 * Module-Private Static State (16 bytes SRAM total — NASA Rules 3 & 6)
 * ========================================================================= */
static uint8_t g_db_cnt0 = 0U;
static uint8_t g_db_cnt1 = 0U;
static uint8_t g_db_stable = 0U;

static uint16_t g_adc_accum = 0U;         /* 4x fixed-point IIR accumulator */
static uint16_t g_timer_remaining_s = 0U; /* Remaining TIMER seconds */

static uint8_t g_flags = 0U;
static uint8_t g_bat_state = BAT_STATE_OK;
static uint8_t g_bat_debounce_ticks = 0U;
static uint8_t g_adc_fault_count = 0U;
static uint8_t g_flash_ticks = 0U;
static uint8_t g_timer_subticks = 0U;
static uint8_t g_blink_ticks = 0U;
static uint8_t g_startup_ticks = 0U;

static uint8_t g_out_pwm_duty = PWM_DUTY_OFF;
static uint8_t g_out_led_mask = 0x00U;

/* =========================================================================
 * Module-Private Static Helpers (Zero Pointer Indirection — NASA Rule 9)
 * ========================================================================= */

static uint8_t debounce_update(uint8_t raw_inputs) {
    uint8_t masked_raw = (uint8_t)(raw_inputs & PORTA_ACTIVE_INPUT_MASK);
    uint8_t prev_stable = g_db_stable;
    uint8_t delta = (uint8_t)(masked_raw ^ g_db_stable);
    uint8_t matured = 0U;

    g_db_cnt1 = (uint8_t)((g_db_cnt1 ^ g_db_cnt0) & delta);
    g_db_cnt0 = (uint8_t)((uint8_t)(~g_db_cnt0) & delta);
    matured = (uint8_t)(delta & (uint8_t)(~g_db_cnt0) & (uint8_t)(~g_db_cnt1));
    g_db_stable = (uint8_t)(g_db_stable ^ matured);

    return (uint8_t)(g_db_stable & (uint8_t)(~prev_stable));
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
            if (adc >= ADC_THRESH_CUTOFF_RECOVER) {
                bat_step_transition(BAT_RECOVER_DEBOUNCE_TICKS, BAT_STATE_OK);
            } else {
                g_bat_debounce_ticks = 0U;
            }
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

static void modes_handle_buttons(uint8_t pressed_edges) {
    if ((pressed_edges & PIN_RA0_REMOTE_MASK) != 0U) {
        if (((g_flags & CTRL_FLAG_LAMP_EN) != 0U) &&
            ((g_flags & CTRL_FLAG_TIMER_EXP) == 0U)) {
            g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_LAMP_EN));
        } else {
            g_flags = (uint8_t)((g_flags | CTRL_FLAG_LAMP_EN) &
                                (uint8_t)(~CTRL_FLAG_TIMER_EXP));
        }
    }

    if ((pressed_edges & PIN_RA1_FLASH_MASK) != 0U) {
        g_flags = (uint8_t)((g_flags ^ CTRL_FLAG_FLASH_ACT) | CTRL_FLAG_FLASH_ON);
        g_flash_ticks = 0U;
    }

    if ((pressed_edges & PIN_RA2_TIMER_MASK) != 0U) {
        if (((g_flags & CTRL_FLAG_TIMER_ACT) != 0U) &&
            ((g_flags & CTRL_FLAG_TIMER_EXP) == 0U)) {
            g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_TIMER_ACT));
            g_timer_remaining_s = 0U;
            g_timer_subticks = 0U;
        } else {
            g_flags = (uint8_t)((g_flags | CTRL_FLAG_TIMER_ACT | CTRL_FLAG_LAMP_EN) &
                                (uint8_t)(~CTRL_FLAG_TIMER_EXP));
            g_timer_subticks = 0U;
            g_timer_remaining_s = TIMER_DURATION_SECONDS;
        }
    }
}

static void modes_advance_timers(void) {
    if ((g_flags & CTRL_FLAG_FLASH_ACT) != 0U) {
        g_flash_ticks++;
        if (g_flash_ticks >= FLASH_HALF_PERIOD_TICKS) {
            g_flash_ticks = 0U;
            g_flags = (uint8_t)(g_flags ^ CTRL_FLAG_FLASH_ON);
        }
    } else {
        g_flags = (uint8_t)(g_flags | CTRL_FLAG_FLASH_ON);
        g_flash_ticks = 0U;
    }

    if (((g_flags & CTRL_FLAG_TIMER_ACT) != 0U) &&
        ((g_flags & CTRL_FLAG_TIMER_EXP) == 0U)) {
        g_timer_subticks++;
        if (g_timer_subticks >= TICKS_PER_SECOND) {
            g_timer_subticks = 0U;
            if (g_timer_remaining_s > 0U) {
                g_timer_remaining_s--;
            }
            if (g_timer_remaining_s == 0U) {
                g_flags = (uint8_t)((g_flags | CTRL_FLAG_TIMER_EXP) &
                                    (uint8_t)(~(CTRL_FLAG_TIMER_ACT | CTRL_FLAG_LAMP_EN)));
            }
        }
    }

    g_blink_ticks++;
    if (g_blink_ticks >= CUTOFF_LED_BLINK_TICKS) {
        g_blink_ticks = 0U;
        g_flags = (uint8_t)(g_flags ^ CTRL_FLAG_BLINK_ON);
    }
}

static uint8_t select_brightness_duty(void) {
    if ((g_db_stable & PIN_RA5_DIM1_MASK) != 0U) {
        return PWM_DUTY_DIM1;   /* 75% (priority over DIM2) */
    }
    if ((g_db_stable & PIN_RA4_DIM2_MASK) != 0U) {
        return PWM_DUTY_DIM2;   /* 25% */
    }
    return PWM_DUTY_NORMAL;     /* 100% when neither DIM1 nor DIM2 connected */
}

static uint8_t compute_led_mask(void) {
    uint8_t leds = 0x00U;
    uint8_t dim_active = 0U;

    switch (g_bat_state) {
        case BAT_STATE_OK:
            break;
        case BAT_STATE_LOW:
            leds = (uint8_t)(leds | PIN_RC1_LOW_BTY_LED_MASK);
            break;
        case BAT_STATE_CUTOFF:
            if ((g_flags & CTRL_FLAG_BLINK_ON) != 0U) {
                leds = (uint8_t)(leds | PIN_RC1_LOW_BTY_LED_MASK);
            }
            break;
        case BAT_STATE_FAULT:
        default:
            if ((g_flags & CTRL_FLAG_BLINK_ON) != 0U) {
                leds = PORTC_LED_ALLOWED_MASK;
            }
            return leds;
    }

    dim_active = (uint8_t)(g_db_stable & (PIN_RA5_DIM1_MASK | PIN_RA4_DIM2_MASK));
    if (((g_flags & (CTRL_FLAG_FLASH_ACT | CTRL_FLAG_TIMER_ACT)) != 0U) ||
        (dim_active != 0U)) {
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
    g_timer_remaining_s = 0U;
    g_flags = (uint8_t)(CTRL_FLAG_LAMP_EN | CTRL_FLAG_FLASH_ON | CTRL_FLAG_BLINK_ON);
    g_bat_state = BAT_STATE_OK;
    g_bat_debounce_ticks = 0U;
    g_adc_fault_count = 0U;
    g_flash_ticks = 0U;
    g_timer_subticks = 0U;
    g_blink_ticks = 0U;
    g_startup_ticks = 0U;
    g_out_pwm_duty = PWM_DUTY_OFF;
    g_out_led_mask = 0x00U;
}

void torch_ctrl_step_10ms(uint8_t raw_inputs, uint16_t adc_sample, uint8_t adc_ok) {
    uint8_t pressed_edges = debounce_update(raw_inputs);
    uint8_t duty = PWM_DUTY_OFF;

    battery_update(adc_sample, adc_ok);

    /* Hold lamp OFF during initial 50 ms settle while debouncer & ADC prime */
    if (g_startup_ticks < STARTUP_SETTLE_TICKS) {
        g_startup_ticks++;
        g_out_pwm_duty = PWM_DUTY_OFF;
        g_out_led_mask = compute_led_mask();
        g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_FAILSAFE));
        return;
    }

    modes_handle_buttons(pressed_edges);
    modes_advance_timers();

    /* Highest priority: battery cutoff (<= 10.5 V) or hardware fault -> 0% PWM */
    if ((g_bat_state == BAT_STATE_CUTOFF) || (g_bat_state == BAT_STATE_FAULT)) {
        g_out_pwm_duty = PWM_DUTY_OFF;
        g_out_led_mask = compute_led_mask();
        g_flags = (uint8_t)(g_flags | CTRL_FLAG_FAILSAFE);
        return;
    }

    g_flags = (uint8_t)(g_flags & (uint8_t)(~CTRL_FLAG_FAILSAFE));

    if (((g_flags & CTRL_FLAG_LAMP_EN) != 0U) &&
        ((g_flags & CTRL_FLAG_TIMER_EXP) == 0U) &&
        (((g_flags & CTRL_FLAG_FLASH_ACT) == 0U) ||
         ((g_flags & CTRL_FLAG_FLASH_ON) != 0U))) {
        duty = select_brightness_duty();
    } else {
        duty = PWM_DUTY_OFF;
    }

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
