/**
 * @file pic16f676_hal.c
 * @brief PIC16F676 Hardware Abstraction Layer (DS40039E) and host test mock.
 *
 * Register bit assignments verified against Microchip DS40039E:
 *   - CMCON (19h):      0x07 = Comparators OFF (RA0-RA2 digital I/O)
 *   - ANSEL (91h):      0x10 = Only AN4 (RC0) analog; all others digital
 *   - TRISA (85h):      0x3F = RA0..RA5 all inputs
 *   - TRISC (87h):      0x19 = RC0, RC3(GND), RC4(GND) inputs; RC1, RC2, RC5 outputs
 *   - WPUA  (95h):      0x37 = Weak pull-ups on RA0, RA1, RA2, RA4, RA5
 *   - OPTION_REG (81h): 0x0D = Global PORTA pull-ups ON (nRAPU=0), WDT prescaler 1:32
 *   - ADCON1 (9Fh):     0x10 = ADC clock FOSC/8 (TAD = 2.0 us at 4 MHz)
 *   - ADCON0 (1Fh):     0x91 = Right-justified, VDD ref, AN4 selected, ADON=1
 *   - T1CON  (10h):     0x01 = Timer1 ON, internal FOSC/4 clock, 1:1 prescaler
 */

#include "pic16f676_hal.h"
#include "config.h"

#ifdef __XC8
#include <xc.h>
#endif

/* =========================================================================
 * Module-Private Static State (Zero Heap Allocation — NASA Rule 3 & 6)
 * ========================================================================= */
static volatile uint8_t g_pwm_duty_target = PWM_DUTY_OFF;
static volatile uint8_t g_pwm_duty_active = PWM_DUTY_OFF;
static volatile uint8_t g_pwm_step = 0U;
static volatile uint8_t g_pwm_period_count = 0U;
static volatile uint8_t g_led_portc_mask = 0x00U;
static volatile uint8_t g_tick_10ms_flag = 0U;

#ifndef __XC8
/* Host test mock registers (excluded from PIC16F676 target build) */
static uint8_t g_mock_porta = 0x3FU;
static uint8_t g_mock_portc = 0x00U;
static uint16_t g_mock_adc_val = 820U; /* ~12.0 V nominal default */
static hal_status_t g_mock_adc_status = HAL_OK;
static uint8_t g_mock_wdt_clears = 0U;
#endif

void hal_init(void) {
    g_pwm_duty_target = PWM_DUTY_OFF;
    g_pwm_duty_active = PWM_DUTY_OFF;
    g_pwm_step = 0U;
    g_pwm_period_count = 0U;
    g_led_portc_mask = 0x00U;
    g_tick_10ms_flag = 0U;

#ifdef __XC8
    /* Disable all interrupts during peripheral setup */
    INTCON = 0x00U;
    PIE1 = 0x00U;
    PIR1 = 0x00U;

    /* Pre-load outputs LOW before enabling TRIS drivers (prevents MOSFET glitch) */
    PORTA = 0x00U;
    PORTC = 0x00U;

    /* Disable analog comparator and voltage reference so RA0..RA2 are digital */
    CMCON = 0x07U;
    VRCON = 0x00U;

    /* Configure only AN4 (RC0 / Pin 10) as analog; all other pins digital */
    ANSEL = ANSEL_INIT_VALUE;

    /* Set pin directions: RC3 & RC4 remain inputs (tied to GND on PCB) */
    TRISA = TRISA_INIT_VALUE;
    TRISC = TRISC_INIT_VALUE;

    /* Enable internal weak pull-ups on RA0,1,2,4,5 so disabled inputs never float */
    WPUA = WPUA_INIT_VALUE;

    /* nRAPU = 0 (enable PORTA pull-ups), PSA = 1 (WDT), PS = 101 (1:32 ~576 ms) */
    OPTION_REG = 0x0DU;

    /* Configure 10-bit ADC on AN4: FOSC/8 (TAD=2 us), right-justified, VDD ref */
    ADCON1 = 0x10U;
    ADCON0 = 0x91U;

    /* Configure Timer1 for 250 us tick (1:1 prescaler -> 4 ticks = 1 kHz PWM) */
    T1CON = 0x00U;
    TMR1H = TMR1_RELOAD_HIGH;
    TMR1L = TMR1_RELOAD_LOW;
    PIR1 = (uint8_t)(PIR1 & (uint8_t)(~0x01U));
    PIE1 = 0x01U; /* Enable TMR1IE */
#else
    g_mock_portc = 0x00U;
    g_mock_wdt_clears = 0U;
#endif
}

void hal_start_timer_pwm(void) {
#ifdef __XC8
    /* Clear any stale Timer1 flag, start Timer1, enable PEIE + GIE */
    PIR1 = (uint8_t)(PIR1 & (uint8_t)(~0x01U));
    T1CON = 0x01U;
    INTCON = 0xC0U;
#endif
}

void hal_watchdog_clear(void) {
#ifdef __XC8
    CLRWDT();
#else
    g_mock_wdt_clears++;
#endif
}

uint8_t hal_read_active_inputs(void) {
    uint8_t raw_port = 0x00U;
    uint8_t active_mask = 0x00U;

#ifdef __XC8
    raw_port = PORTA;
#else
    raw_port = g_mock_porta;
#endif

    /* Switches/buttons are active-LOW to GND; invert and mask valid input bits */
    active_mask = (uint8_t)((uint8_t)(~raw_port) & PORTA_ACTIVE_INPUT_MASK);
    return active_mask;
}

hal_status_t hal_adc_read_vbat(uint16_t *out_adc) {
    if (out_adc == (uint16_t *)0) {
        return HAL_ERR_PARAM;
    }

#ifdef __XC8
    uint8_t iter = 0U;
    uint16_t result = 0U;

    /* Start AN4 conversion in one atomic write (ADFM=1, VDD ref, AN4, GO=1, ADON=1) */
    ADCON0 = 0x93U;

    /* Bounded polling loop (NASA Rule 2): ~22 us conversion completes well within bound */
    for (iter = 0U; iter < ADC_POLL_MAX_ITERS; iter++) {
        if ((ADCON0 & 0x02U) == 0U) {
            break;
        }
    }

    if ((ADCON0 & 0x02U) != 0U) {
        *out_adc = 0U;
        return HAL_ERR_TIMEOUT;
    }

    result = (uint16_t)(((uint16_t)(ADRESH & 0x03U) << 8U) | (uint16_t)ADRESL);
    if (result > ADC_MAX_VALUE) {
        result = ADC_MAX_VALUE;
    }

    *out_adc = result;
    return HAL_OK;
#else
    if (g_mock_adc_status != HAL_OK) {
        *out_adc = 0U;
        return g_mock_adc_status;
    }

    if (g_mock_adc_val > ADC_MAX_VALUE) {
        *out_adc = ADC_MAX_VALUE;
    } else {
        *out_adc = g_mock_adc_val;
    }
    return HAL_OK;
#endif
}

void hal_set_pwm_duty(uint8_t duty_steps) {
    uint8_t clamped = duty_steps;
    if (clamped > PWM_TOTAL_STEPS) {
        clamped = PWM_TOTAL_STEPS;
    }
    /* Single-byte write is atomic on 8-bit PIC16F676 */
    g_pwm_duty_target = clamped;
}

void hal_set_leds(uint8_t led_mask) {
    /* Strictly restrict output bits to RC1 and RC2 (never touch RC3/RC4/RC5) */
    g_led_portc_mask = (uint8_t)(led_mask & PORTC_LED_ALLOWED_MASK);
}

void hal_force_failsafe_off(uint8_t led_mask) {
    uint8_t safe_leds = (uint8_t)(led_mask & PORTC_LED_ALLOWED_MASK);

#ifdef __XC8
    uint8_t saved_intcon = INTCON;
    INTCON = (uint8_t)(INTCON & (uint8_t)(~0x80U)); /* Disable GIE briefly */
    g_pwm_duty_target = PWM_DUTY_OFF;
    g_pwm_duty_active = PWM_DUTY_OFF;
    g_led_portc_mask = safe_leds;
    PORTC = safe_leds; /* Full-byte write: RC5 = 0 immediately, zero RMW */
    if ((saved_intcon & 0x80U) != 0U) {
        INTCON = (uint8_t)(INTCON | 0x80U);
    }
#else
    g_pwm_duty_target = PWM_DUTY_OFF;
    g_pwm_duty_active = PWM_DUTY_OFF;
    g_led_portc_mask = safe_leds;
    g_mock_portc = safe_leds;
#endif
}

uint8_t hal_consume_tick_10ms(void) {
    if (g_tick_10ms_flag != 0U) {
        g_tick_10ms_flag = 0U;
        return 1U;
    }
    return 0U;
}

void hal_pwm_isr_tick(void) {
    uint8_t pwm_bit = 0x00U;
    uint8_t portc_out = 0x00U;

    /* Latch target duty only at start of PWM period for glitch-free transitions */
    if (g_pwm_step == 0U) {
        uint8_t latched = g_pwm_duty_target;
        if (latched > PWM_TOTAL_STEPS) {
            latched = PWM_DUTY_OFF; /* Fail-safe on corrupt duty value */
        }
        g_pwm_duty_active = latched;
    }

    if (g_pwm_step < g_pwm_duty_active) {
        pwm_bit = PIN_RC5_PWM_OUT_MASK;
    }

    /* Single full-byte write to PORTC avoids RMW hazards and never drives RC3/RC4 */
    portc_out = (uint8_t)((g_led_portc_mask & PORTC_LED_ALLOWED_MASK) | pwm_bit);
#ifdef __XC8
    PORTC = portc_out;
#else
    g_mock_portc = portc_out;
#endif

    g_pwm_step++;
    if (g_pwm_step >= PWM_TOTAL_STEPS) {
        g_pwm_step = 0U;
        g_pwm_period_count++;
        if (g_pwm_period_count >= PWM_PERIODS_PER_SYS_TICK) {
            g_pwm_period_count = 0U;
            g_tick_10ms_flag = 1U;
        }
    }
}

#ifndef __XC8
uint8_t hal_mock_get_portc(void) {
    return g_mock_portc;
}

void hal_mock_set_porta_raw(uint8_t porta_raw) {
    g_mock_porta = (uint8_t)(porta_raw & 0x3FU);
}

void hal_mock_set_adc_value(uint16_t adc_value, hal_status_t status) {
    g_mock_adc_val = adc_value;
    g_mock_adc_status = status;
}

uint8_t hal_mock_get_wdt_clear_count(void) {
    return g_mock_wdt_clears;
}
#endif
