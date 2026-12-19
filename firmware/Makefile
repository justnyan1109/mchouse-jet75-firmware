# Custom firmware build. Select board with: make BOARD=jet75ii
BOARD     ?= jet75ii
TOOLCHAIN ?= $(HOME)/.local/tools/riscv-xpack/bin
CC        := $(TOOLCHAIN)/riscv-none-elf-gcc
OBJCOPY   := $(TOOLCHAIN)/riscv-none-elf-objcopy
SIZE      := $(TOOLCHAIN)/riscv-none-elf-size
PYTHON    ?= python3
# Official stock V1.16 image (not redistributed): put it at stock/update_jet75II.bin
# or override with: make STOCK=/path/to/update_jet75II.bin
STOCK     ?= stock/update_jet75II.bin

BOARD_DIR := boards/$(BOARD)
ARCH    := -march=rv32imc_zicsr_zifencei -mabi=ilp32
CFLAGS  := $(ARCH) -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections -fno-common \
           -msmall-data-limit=8 -mno-save-restore -MMD -MP -Wall -Wno-unused-parameter \
           -I . -I src -I $(BOARD_DIR) \
           -DBOARD_HEADER='"$(BOARD_DIR)/board.h"' \
           -I sdk/SRC/Peripheral/inc -I sdk/SRC/Core -I sdk/SRC/Debug
LDFLAGS := $(ARCH) -T $(BOARD_DIR)/Link.ld -nostdlib -nostartfiles -Wl,--gc-sections -Wl,-Map=build/fw.map

VPATH := src src/api sdk/SRC/Core sdk/SRC/Debug sdk/SRC/Peripheral/src

API_OBJS := build/api_system.o build/api_time.o build/api_gpio.o build/api_adc.o build/api_i2c.o build/api_flash.o build/api_usb.o
OBJS := build/main.o build/proto.o build/hid.o build/cdc.o build/sensor.o build/keys.o build/axes.o build/macros.o build/settings.o build/bootflag.o build/ota.o build/usb_desc.o build/minilib.o build/leds.o build/lighting.o build/profiles.o \
        $(API_OBJS) \
        build/ch32v30x_usbhs_device.o build/system_ch32v30x.o \
        build/core_riscv.o build/debug.o \
        build/ch32v30x_rcc.o build/ch32v30x_gpio.o build/ch32v30x_flash.o \
        build/ch32v30x_iwdg.o build/ch32v30x_tim.o build/ch32v30x_dma.o \
        build/ch32v30x_adc.o build/ch32v30x_usart.o build/ch32v30x_misc.o \
        build/ch32v30x_i2c.o build/startup_ch32v30x.o

all: build/jet75_fw.bin build/jet75_fw.ota

build:
	mkdir -p build

build/%.o: %.c | build
	$(CC) $(CFLAGS) -c $< -o $@

DEPS := $(OBJS:.o=.d)
-include $(DEPS)

build/%.o: %.S | build
	$(CC) $(ARCH) -c $< -o $@

build/jet75_fw.elf: $(OBJS) $(BOARD_DIR)/Link.ld
	$(CC) $(OBJS) $(LDFLAGS) -o $@

build/jet75_fw.raw.bin: build/jet75_fw.elf
	$(OBJCOPY) -O binary $< $@

STOCK_DEP := $(wildcard $(STOCK))

build/jet75_fw.bin: build/jet75_fw.raw.bin tools/mkimage.py $(BOARD_DIR)/board.h $(STOCK_DEP)
	$(PYTHON) tools/mkimage.py --board $(BOARD_DIR)/board.h --stock $(STOCK) build/jet75_fw.raw.bin $@
	$(SIZE) build/jet75_fw.elf

# mkimage writes the .ota next to the .bin; regenerate both if the package was removed
build/jet75_fw.ota: build/jet75_fw.bin
	@test -f $@ || $(PYTHON) tools/mkimage.py --board $(BOARD_DIR)/board.h --stock $(STOCK) build/jet75_fw.raw.bin build/jet75_fw.bin

clean:
	rm -rf build

.PHONY: all clean
