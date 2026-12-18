# Custom firmware build. Select board with: make BOARD=jet75ii
BOARD     ?= jet75ii
TOOLCHAIN ?= $(HOME)/.local/tools/riscv-xpack/bin
CC        := $(TOOLCHAIN)/riscv-none-elf-gcc
OBJCOPY   := $(TOOLCHAIN)/riscv-none-elf-objcopy
SIZE      := $(TOOLCHAIN)/riscv-none-elf-size
PYTHON    ?= python3

BOARD_DIR := boards/$(BOARD)
ARCH    := -march=rv32imc_zicsr_zifencei -mabi=ilp32
CFLAGS  := $(ARCH) -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections -fno-common \
           -msmall-data-limit=8 -mno-save-restore -Wall -Wno-unused-parameter \
           -I . -I src -I $(BOARD_DIR) \
           -DBOARD_HEADER='"$(BOARD_DIR)/board.h"' \
           -I sdk/SRC/Peripheral/inc -I sdk/SRC/Core -I sdk/SRC/Debug
LDFLAGS := $(ARCH) -T $(BOARD_DIR)/Link.ld -nostdlib -nostartfiles -Wl,--gc-sections -Wl,-Map=build/fw.map

VPATH := src sdk/SRC/Core sdk/SRC/Debug sdk/SRC/Peripheral/src

OBJS := build/main.o build/proto.o build/hid.o build/sensor.o build/keys.o build/settings.o build/flashrw.o build/bootflag.o build/usb_desc.o build/minilib.o build/leds.o build/lighting.o \
        build/ch32v30x_usbhs_device.o build/system_ch32v30x.o \
        build/core_riscv.o build/debug.o \
        build/ch32v30x_rcc.o build/ch32v30x_gpio.o build/ch32v30x_flash.o \
        build/ch32v30x_iwdg.o build/ch32v30x_tim.o build/ch32v30x_dma.o \
        build/ch32v30x_adc.o build/ch32v30x_usart.o build/ch32v30x_misc.o \
        build/ch32v30x_i2c.o build/startup_ch32v30x.o

all: build/jet75_fw.bin

build:
	mkdir -p build

build/%.o: %.c | build
	$(CC) $(CFLAGS) -c $< -o $@

build/%.o: %.S | build
	$(CC) $(ARCH) -c $< -o $@

build/jet75_fw.elf: $(OBJS) $(BOARD_DIR)/Link.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

build/jet75_fw.raw.bin: build/jet75_fw.elf
	$(OBJCOPY) -O binary $< $@

build/jet75_fw.bin: build/jet75_fw.raw.bin tools/mkimage.py $(BOARD_DIR)/board.h
	$(PYTHON) tools/mkimage.py --board $(BOARD_DIR)/board.h build/jet75_fw.raw.bin $@
	$(SIZE) build/jet75_fw.elf

clean:
	rm -rf build

.PHONY: all clean
