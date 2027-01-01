# Makefile — CONTROL CIRCUIT SL-II (Microchip PIC16F676)
# Optimal Target Compiler: Microchip MPLAB XC8 (xc8-cc, C99 mode)
# Host Verification:       Strict GCC (-Wall -Wextra -Werror -Wpedantic)

XC8      ?= $(firstword $(wildcard $(HOME)/.local/opt/microchip/xc8/xc8-v*/bin/xc8-cc) xc8-cc)
DFP      ?= $(firstword $(wildcard $(HOME)/.local/opt/microchip/packs/PIC16Fxxx_DFP/*/xc8))
HOST_CC  ?= gcc
MCU      := 16F676

BUILD_DIR := build
INC_DIR   := include
SRC_DIR   := src
TEST_DIR  := tests

FW_SRCS   := $(SRC_DIR)/main.c $(SRC_DIR)/pic16f676_hal.c $(SRC_DIR)/torch_ctrl.c
FW_HEX    := $(BUILD_DIR)/control_circuit_sl2.hex
REL_DIR   := firmware
REL_HEX   := $(REL_DIR)/control_circuit_sl2.hex
TEST_BIN  := $(BUILD_DIR)/test_torch

DFP_FLAG  := $(if $(DFP),-mdfp=$(DFP),)

# XC8 flags: C99, O2 optimization, -mno-osccal (safe if programmer erases 0x3FF),
# strict warning level (-mwarn=0), map + memory summary
XC8_FLAGS := -mcpu=$(MCU) $(DFP_FLAG) -std=c99 -O2 -I$(INC_DIR) \
             -mno-osccal -mwarn=0 \
             -Wl,-Map=$(BUILD_DIR)/control_circuit_sl2.map \
             -msummary=default,-psect,-class,+mem,-hex,-file

# Host strict C99 flags (NASA Power of 10 Rule 10)
HOST_CFLAGS := -std=c99 -O2 -I$(INC_DIR) \
               -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow \
               -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wcast-qual

.PHONY: all firmware test syntax-check audit clean

all: firmware

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

firmware: $(BUILD_DIR)
	@command -v $(XC8) >/dev/null 2>&1 || { \
		echo "ERROR: '$(XC8)' not found in PATH."; \
		echo "Install Microchip MPLAB XC8 (see README.md) or pass XC8=/path/to/xc8-cc"; \
		exit 1; \
	}
	$(XC8) $(XC8_FLAGS) $(FW_SRCS) -o $(FW_HEX)
	mkdir -p $(REL_DIR)
	cp $(FW_HEX) $(REL_HEX)
	@echo "Built PIC16F676 firmware: $(REL_HEX)"

test: $(BUILD_DIR)
	$(HOST_CC) $(HOST_CFLAGS) $(SRC_DIR)/torch_ctrl.c $(SRC_DIR)/pic16f676_hal.c $(TEST_DIR)/test_torch.c -o $(TEST_BIN)
	./$(TEST_BIN)

syntax-check:
	$(HOST_CC) $(HOST_CFLAGS) -fsyntax-only $(SRC_DIR)/main.c $(SRC_DIR)/pic16f676_hal.c $(SRC_DIR)/torch_ctrl.c
	@echo "Strict host C99 syntax & warning check passed (0 warnings)."

audit:
	@python3 scripts/nasa_audit.py

clean:
	rm -rf $(BUILD_DIR)
