# Micro Smalltalk for the STM32F405. Needs gcc-arm-none-eabi, and dfu-util.
#   make                 build
#   make flash           ... and put it on a board (see docs/stm32f405.md about the bootloader)
#   make flash-bundle BUNDLE=../../build/blink.img
#   make erase-bundle
#   make flash-board BOARD=WeActF405      the table with its pins, see ../../boards
#   make flash-device DEVICE=path/to/device          the table and application of a device
# HSE_MHZ is the board's crystal: 8 for the WeAct Core Board, 12 for others.
HSE_MHZ ?= 8
ROOT = ../..
BUILD ?= $(ROOT)/build/stm32
CROSS = arm-none-eabi-
USB = $(ROOT)/ports/third_party/tinyusb/src
CORE = objmem gc interp process exceptions prims compiler print floats classes image api link debug i2c table settings
SRC = $(CORE:%=$(ROOT)/src/%.c) $(ROOT)/ports/port.c $(ROOT)/build/base_image.c $(ROOT)/ports/c_library.c $(ROOT)/ports/usb_console.c \
      start.c hal_stm32.c bus_stm32.c main.c \
      $(USB)/tusb.c $(USB)/common/tusb_fifo.c $(USB)/device/usbd.c $(USB)/device/usbd_control.c \
      $(USB)/class/cdc/cdc_device.c $(USB)/portable/synopsys/dwc2/dcd_dwc2.c $(USB)/portable/synopsys/dwc2/dwc2_common.c
OBJ = $(addprefix $(BUILD)/,$(notdir $(SRC:.c=.o)))
VPATH = $(sort $(dir $(SRC)))
CPU = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16
# The asserts are for the tests on Linux.
# uint32_t is unsigned long here, the same size as the unsigned %u expects.
# 1: I2C by the hardware. Run make clean after changing it.
HARDWARE_I2C ?= 0
CFLAGS = $(CPU) -DHARDWARE_I2C=$(HARDWARE_I2C) -std=gnu11 -O2 -g -Wall -Wextra -Wno-format -Wno-unused -Wno-override-init -DNDEBUG -ffunction-sections -fdata-sections -fno-common \
         -DSTM32F405xx -DHSE_MHZ=$(HSE_MHZ) -I. -I$(ROOT)/src -I$(ROOT)/ports -isystem third_party/cmsis -isystem $(USB)
LDFLAGS = $(CPU) -T stm32f405.ld -nostartfiles --specs=nano.specs -Wl,--gc-sections -Wl,-Map=$(BUILD)/firmware.map -Wl,--no-warn-rwx-segments

all: $(BUILD)/firmware.bin
$(BUILD)/firmware.bin: $(BUILD)/firmware.elf
	$(CROSS)objcopy -O binary $< $@
	@$(CROSS)size $<
$(BUILD)/firmware.elf: $(OBJ) stm32f405.ld
	$(CROSS)gcc $(LDFLAGS) $(OBJ) -lm -o $@
$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CROSS)gcc $(CFLAGS) -MMD -MP -c $< -o $@
$(BUILD):
	mkdir -p $@
$(ROOT)/build/base_image.c: $(wildcard $(ROOT)/lib/*.st $(ROOT)/src/*.[ch] $(ROOT)/tools/*.[ch])
	$(MAKE) -C $(ROOT) build/base_image.c

flash: $(BUILD)/firmware.bin
	@python3 flash.py 0x08000000 $<
flash-bundle:
	@python3 flash.py 0x08080000 $(BUNDLE)
erase-bundle:
	@mkdir -p $(BUILD) && printf '\377\377\377\377' > $(BUILD)/empty.bin
	@python3 flash.py 0x08080000 $(BUILD)/empty.bin
flash-board: | $(BUILD)
	@test -n "$(BOARD)" || { echo "which one? BOARD= one of: $(notdir $(basename $(wildcard $(ROOT)/boards/*.txt)))"; exit 1; }
	@$(MAKE) -s -C $(ROOT) build/mstc
	@$(ROOT)/build/mstc -t -o $(BUILD)/board.bin $(ROOT)/boards/$(BOARD).txt
	@python3 flash.py 0x08060000 $(BUILD)/board.bin
flash-device: | $(BUILD)
	@test -n "$(DEVICE)" || { echo "which one? DEVICE= a folder with a device.txt"; exit 1; }
	@$(MAKE) -s -C $(ROOT) build/mstc build/base.img
	@$(ROOT)/build/mstc -t -o $(BUILD)/board.bin $(DEVICE)
	@$(ROOT)/build/mstc -b $(ROOT)/build/base.img -o $(BUILD)/application.img $(DEVICE)
	@python3 flash.py 0x08060000 $(BUILD)/board.bin 0x08080000 $(BUILD)/application.img

clean:
	rm -rf $(BUILD)
.PHONY: all flash flash-device flash-board flash-bundle erase-bundle clean
-include $(OBJ:.o=.d)
