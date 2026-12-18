# Coding Guidelines — Control Circuit SL-II (PIC16F676)

This project follows **NASA JPL's "The Power of 10: Rules for Developing Safety-Critical Code"** (Gerard J. Holzmann, NASA/JPL Laboratory for Reliable Software), adapted for bare-metal 8-bit firmware on the **Microchip PIC16F676** (1024 words Flash, 64 bytes SRAM, 8-level hardware call stack, 4 MHz `INTOSC`).

---

## Target Hardware Constraints (PIC16F676)

- **Program Memory:** 1024 words (14-bit) Flash
- **Data Memory:** 64 bytes SRAM (no heap)
- **Hardware Call Stack:** 8 levels deep (shared between main context and ISR)
- **Peripherals Used:** GPIO (`PORTA`, `PORTC`), 10-bit ADC (`AN4` on `RC0`), Timers (`TMR0` / `TMR1` for deterministic software PWM and timing), Watchdog Timer (`WDT`)

---

## NASA JPL Power of 10 — Project Rules

### Rule 1: Simple Control Flow Only
- Restrict all code to simple, structured control-flow constructs (`if`/`else`, `switch`, bounded `for`/`while`).
- **No `goto`**, no `setjmp`/`longjmp`, and **no direct or indirect recursion**.
- On PIC16F676, recursion is strictly forbidden due to the fixed 8-level hardware call stack. Call depth must remain statically verifiable and well below the limit (target max depth: **<= 4 levels** including ISR).

### Rule 2: Fixed Upper Bounds on All Loops
- Every loop (except the single top-level superloop `for (;;)`) **must** have a statically provable, finite upper bound.
- All hardware polling loops (e.g., ADC `GO/nDONE` wait, oscillator ready wait) **must** include an explicit iteration timeout counter so a hardware fault cannot lock up the MCU.

### Rule 3: No Dynamic Memory Allocation
- **Zero dynamic memory allocation** (`malloc`, `calloc`, `realloc`, `free`) anywhere in the project — not even during initialization.
- All state, buffers, counters, and lookup tables must be **statically allocated** at compile time with fixed sizes so RAM usage is 100% deterministic and auditable from the linker map.

### Rule 4: Short, Single-Purpose Functions
- Keep every function concise and focused on a single responsibility (target **<= 60 lines**, fitting on one screen).
- Avoid monolithic functions; decompose initialization, input debouncing, ADC sampling, state transitions, and PWM updates into small, readable units (while staying within the PIC call-stack budget; use `static inline` where appropriate).

### Rule 5: High Assertion / Defensive Check Density
- Validate assumptions, state invariants, and array/table indices defensively (target at least 2 checks per non-trivial function).
- On bare-metal PIC (where `assert()` cannot print to a console), failed invariants must transition the system to a **defined fail-safe state** (e.g., force lamp PWM OFF, clamp values to safe bounds, indicate fault or allow controlled watchdog reset) rather than continuing with corrupt state.
- Every `switch` statement must include a `default:` branch that handles unexpected states safely.

### Rule 6: Declare Data at the Smallest Possible Scope
- Declare variables in the narrowest scope possible.
- Limit file-level state to `static` variables private to the module that owns them.
- Variables shared between an Interrupt Service Routine (ISR) and main code must be declared `volatile`, kept minimal (prefer single-byte `uint8_t` flags/values for atomic access on 8-bit PIC), and protected with critical sections if multi-byte.

### Rule 7: Check All Return Values and Parameters
- Every non-void function's return value must be explicitly checked by the caller (or explicitly cast to `(void)` with justification if intentionally ignored).
- Validate input parameters (e.g., duty cycle clamped to `[0, PWM_MAX]`, ADC channel bounds, state enum validity) inside every function that accepts them.

### Rule 8: Minimal Preprocessor Usage
- Restrict preprocessor use to `#include` header guards and simple constant `#define`s (pin mappings, timing constants, threshold values, compile-time configuration).
- **No complex function-like macros**, no token pasting (`##`), no variable-argument macros, and no conditional compilation spaghetti (`#ifdef` nesting). Prefer `static inline` functions and `enum` / `const` constants.

### Rule 9: Restrict Pointer Usage
- Limit pointer use to at most **one level of dereferencing** (`*p`, never `**p`).
- **No function pointers** (especially important on PIC16F676 where computed jumps/tables are fragile and obscure static call-graph analysis).
- **No pointer arithmetic**; use explicit array indexing with bounds checks instead.

### Rule 10: Compile with All Warnings Enabled and Static Analysis Clean
- Compile with the strictest warning level available for the selected toolchain and treat warnings as errors.
- Aim for **zero compiler warnings** on every build.
- Verify RAM/Flash footprint, call-stack depth, and unused-code reports from the compiler/linker map before every release.

---

## Additional PIC16F676 Embedded Safety Practices

1. **Fixed-Width Integer Types Only:** Always use `<stdint.h>` types (`uint8_t`, `uint16_t`, `int8_t`, etc.) — never bare `int` or `unsigned` whose width is ambiguous.
2. **Avoid Read-Modify-Write (RMW) Hazards:** PIC16F676 lacks `LATA`/`LATC` latch registers. Never perform sequential bit-set/bit-clear operations directly on `PORTA` or `PORTC`; maintain shadow registers (`port_a_shadow`, `port_c_shadow`), modify the shadow byte, and write the full byte to the port register.
3. **Explicit Configuration Bits:** Define all PIC16F676 `__CONFIG` bits explicitly in source (oscillator mode, `WDTE`, `PWRTE`, `MCLRE`, `BOREN`, `CP`, `CPD`) — never rely on IDE defaults.
4. **Safe Unused Pin Configuration:** Unused pins tied to GND on the PCB (such as `RC3`/`RC4`) must remain configured as digital inputs (never driven HIGH as outputs to prevent short circuits).
5. **Deterministic Hardware Initialization:** Explicitly configure `CMCON` (disable comparator on `RA0`–`RA2` if used as digital I/O), `ANSEL` (only enable analog on actual ADC pins like `AN4`/`RC0`), `TRISA`, `TRISC`, `WPUA`, and `OPTION_REG` at startup before enabling interrupts or outputs.
6. **Watchdog Timer Discipline:** Clear the WDT (`CLRWDT()`) **only** at a single deterministic point in the main superloop — never inside an ISR — so a hung main loop triggers a clean recovery.
7. **Integer-Only Arithmetic:** Avoid floating-point math (`float`/`double`) completely; use scaled fixed-point integer arithmetic and compile-time constants to keep code size small and execution timing deterministic.
8. **Fail-Safe Default Output:** Initialize the lamp PWM output pin (`RC5`) LOW before setting it as an output so the MOSFET (`IRFZ44N`) never glitches ON during power-up or reset.
