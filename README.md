# CONTROL CIRCUIT SL-II — PIC16F676 PWM Torch Firmware

Bare-metal, safety-critical firmware for the **CONTROL CIRCUIT SL-II** 12 V halogen torch controller built around the **Microchip PIC16F676** (`DS40039E`), following **NASA JPL's Power of 10** coding guidelines (see [GUIDELINES.md](GUIDELINES.md)).

---

## Optimal Compiler: Microchip MPLAB XC8 (`xc8-cc`)

**MPLAB XC8 (C99 mode)** is the optimal compiler for the PIC16F676:
- Official Microchip compiler with exact `pic16f676.h` SFR definitions and `#pragma config` support.
- Compiled-stack architecture tailored for the PIC16 mid-range 8-level hardware stack and 64-byte banked SRAM.
- Produces significantly smaller, more deterministic Flash/RAM footprints than SDCC's experimental `pic14` backend.

### Installing XC8 on Linux (Arch Linux / Generic)
- **Arch Linux (AUR):** `yay -S microchip-mplabxc8-bin` (installs to `/opt/microchip/xc8/<ver>/bin/xc8-cc`)
- **Any Linux / Windows / macOS:** Download MPLAB XC8 (free version) or MPLAB X IDE from Microchip's website and add `xc8-cc` to your `PATH` (or pass `XC8=/opt/microchip/xc8/<ver>/bin/xc8-cc` to `make`).

---

## Hardware Pinout (PIC16F676 — 14-Pin PDIP)

| Pin | PIC Name | Direction | Circuit Function |
| :-: | :--- | :---: | :--- |
| 1 | `VDD` | Power | `+5 V` from `IC 7805` |
| 2 | `RA5` | Input (WPU) | `DIM-1` (Active-LOW → **75% PWM**, priority over `DIM-2`) |
| 3 | `RA4` | Input (WPU) | `DIM-2` (Active-LOW → **25% PWM**; neither active → **100% PWM**) |
| 4 | `RA3 / MCLR` | Input | `10K` pull-down to GND (`MCLRE = OFF` in config word) |
| 5 | `RC5` | Output | **100 Hz Software PWM** (Active-HIGH → `BC547` → `BC188` → `IRFZ44N` → Halogen Lamp) |
| 6 | `RC4` | Input | Tied to GND on PCB (kept as input, never driven HIGH) |
| 7 | `RC3` | Input | Tied to GND on PCB (kept as input, never driven HIGH) |
| 8 | `RC2` | Output | `FUNCTION LED` via `1K` (Active-HIGH when `DIM1`/`DIM2`/`FLASH`/`TIMER` active) |
| 9 | `RC1` | Output | `LOW BTY LED` via `1K` (Steady ON ≤ 10.8 V; Blinking ≤ 9.5 V cutoff) |
| 10 | `RC0 / AN4` | Analog In | Battery sense via `1K / (1K \|\| 1K)` = **1/3 divider** + `47 µF/16 V` filter |
| 11 | `RA2` | Input (WPU) | `TIMER` toggle/trigger button (Active-LOW, 40 ms debounced) |
| 12 | `RA1` | Input (WPU) | `FLASH` toggle/trigger button (Active-LOW, 40 ms debounced) |
| 13 | `RA0` | Input (WPU) | `REMOTE` toggle/trigger button (Active-LOW, 40 ms debounced) |
| 14 | `VSS` | Power | `GND` |

---

## PWM, Priority & Battery Protection Behavior

- **Software PWM:** Timer1 `500 µs` ISR (`20` steps → **100 Hz** flicker-free halogen PWM, `5%` step resolution):
  - Neither `DIM1` nor `DIM2` active (`NORMAL`): **100%** (`20/20`)
  - `DIM1` active (takes priority over `DIM2` if both active): **75%** (`15/20`)
  - `DIM2` active: **25%** (`5/20`)
  - Disabled / Cutoff / Flash-OFF / Timer-Expired: **0%** (`0/20`)
- **Battery Voltage Monitoring (`AN4`, `VREF = 5.0 V`, `1/3` divider):**
  - **Low Battery Warning:** `<= 10.8 V` (`ADC <= 737`) for `500 ms` → `LOW BTY` LED steady ON (recovers at `>= 11.1 V`).
  - **Low Battery Cutoff (Latched):** `<= 9.5 V` (`3.17 V` at divider, `ADC <= 649`) for `500 ms` (or immediately at boot if resting `<= 9.5 V`) → **latches lamp PWM to 0%** and blinks `LOW BTY` LED. Stays permanently OFF (even if battery voltage rebounds) until the main power switch is turned **OFF and back ON**.
- **Tunable Constants:** Edit [include/config.h](include/config.h) to adjust `FLASH_HALF_PERIOD_TICKS` (default `25` = 2 Hz), `TIMER_DURATION_SECONDS` (default `600` = 10 min), or voltage hysteresis thresholds.

---

## Build & Verification Commands

```bash
# 1. Run strict host C99 syntax check, unit tests, and NASA Power of 10 audit
make syntax-check
make test
make audit

# 2. Build PIC16F676 HEX image with Microchip MPLAB XC8 v4.00
make firmware
# Or specify XC8 / DFP paths explicitly:
make firmware XC8=/path/to/xc8-cc DFP=/path/to/PIC16Fxxx_DFP/xc8
```

### Verified Footprint (MPLAB XC8 v4.00, `-mcpu=16F676 -O2`)
- **Program Flash:** `773 / 1024 words` (`75.5%`)
- **Data SRAM:** `55 / 64 bytes` (`85.9%`)
- **Configuration Word (`0x2007`):** `0x3FCC` (`INTRCIO`, `WDTE=ON`, `PWRTE=ON`, `MCLRE=OFF`, `BOREN=ON`)

Pre-compiled Intel HEX firmware ready to flash: [firmware/control_circuit_sl2.hex](firmware/control_circuit_sl2.hex) (flash via PICkit 3/4/5 or MPLAB IPE — ensure programmer preserves PIC16F676 factory `OSCCAL` and `BG` bandgap calibration bits).
