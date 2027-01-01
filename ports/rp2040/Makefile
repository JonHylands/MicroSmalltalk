# Micro Smalltalk for the RP2040. Needs gcc-arm-none-eabi.
#   make                 build
#   make flash           ... and put it on a board: hold BOOTSEL while you plug it in the first time
#   make flash-bundle BUNDLE=../../build/blink.img
#   make erase-bundle
#   make flash-board BOARD=Pico           the table with its pins, see ../../boards
#   make flash-device DEVICE=path/to/device          the table and application of a device
# SYS_MHZ is the speed of the processor: 200, or 125 with a slightly lower voltage.
# FLASH_DIVIDER: flash is read at so much less than that. 4 suits all boards; 2 is about
# a tenth faster, for those with a good flash chip, such as the Pico.
SYS_MHZ ?= 200
FLASH_DIVIDER ?= 4
ROOT = ../..
BUILD ?= $(ROOT)/build/rp2040
CROSS = arm-none-eabi-
USB = $(ROOT)/ports/third_party/tinyusb/src
SDK ?= third_party/pico-sdk
CORE = objmem gc interp process exceptions prims compiler print floats classes image api link debug i2c table settings prims_net prims_draw third_party/tjpgd
SRC = $(CORE:%=$(ROOT)/src/%.c) $(ROOT)/ports/port.c $(ROOT)/build/base_image.c $(ROOT)/ports/c_library.c $(ROOT)/ports/usb_console.c \
      start.c hal_rp2040.c bus_rp2040.c main.c \
      $(SDK)/rp2_common/hardware_flash/flash.c $(SDK)/rp2_common/pico_bootrom/bootrom.c \
      $(SDK)/rp2_common/hardware_gpio/gpio.c $(SDK)/rp2_common/hardware_timer/timer.c $(SDK)/rp2040/pico_platform/platform.c \
      $(SDK)/rp2_common/pico_fix/rp2040_usb_device_enumeration/rp2040_usb_device_enumeration.c \
      $(USB)/tusb.c $(USB)/common/tusb_fifo.c $(USB)/device/usbd.c $(USB)/device/usbd_control.c \
      $(USB)/class/cdc/cdc_device.c $(USB)/portable/raspberrypi/rp2040/dcd_rp2040.c $(USB)/portable/raspberrypi/rp2040/rp2040_usb.c
OBJ = $(addprefix $(BUILD)/,$(notdir $(SRC:.c=.o))) $(BUILD)/boot2.o
VPATH = $(sort $(dir $(SRC)))
CPU = -mcpu=cortex-m0plus -mthumb
SDK_INCLUDE = -Iinclude $(addprefix -isystem $(SDK)/, common/pico_base_headers/include common/pico_time/include common/pico_sync/include \
      common/pico_binary_info/include common/boot_picoboot_headers/include common/boot_picobin_headers/include common/hardware_claim/include \
      rp2040/pico_platform/include rp2040/hardware_regs/include rp2040/hardware_structs/include rp2040/boot_stage2/asminclude \
      $(addsuffix /include, $(addprefix rp2_common/, boot_bootrom_headers hardware_base hardware_boot_lock hardware_flash hardware_gpio hardware_irq hardware_resets \
      hardware_sync hardware_sync_spin_lock hardware_timer hardware_xip_cache pico_bootrom pico_flash pico_fix/rp2040_usb_device_enumeration \
      pico_platform_compiler pico_platform_panic pico_platform_sections)) rp2_common/cmsis/stub/CMSIS/Core/Include)
DEFINES = -DNDEBUG -DPICO_RP2040=1 -DPICO_ON_DEVICE=1 -DSYS_MHZ=$(SYS_MHZ) -DPICO_FLASH_SPI_CLKDIV=$(FLASH_DIVIDER)
# The asserts are for the tests on Linux.
# uint32_t is unsigned long here, the same size as the unsigned %u expects.
CFLAGS = $(CPU) -std=gnu11 -O2 -g -Wall -Wextra -Wno-format -Wno-unused -Wno-override-init -ffunction-sections -fdata-sections -fno-common \
         $(DEFINES) -I. -I$(ROOT)/src -I$(ROOT)/ports -isystem $(USB) $(SDK_INCLUDE)
SCRIPT ?= rp2040.ld
LDFLAGS = $(CPU) -T $(SCRIPT) -nostartfiles --specs=nano.specs -Wl,--gc-sections -Wl,-Map=$(BUILD)/firmware.map -Wl,--no-warn-rwx-segments

all: $(BUILD)/firmware.bin
$(BUILD)/firmware.bin: $(BUILD)/firmware.elf
	$(CROSS)objcopy -O binary $< $@
	@$(CROSS)size $<
$(BUILD)/firmware.elf: $(OBJ) rp2040.ld
	$(CROSS)gcc $(LDFLAGS) $(OBJ) -lm -o $@
$(BUILD)/%.o: %.c Makefile | $(BUILD)
	$(CROSS)gcc $(CFLAGS) -MMD -MP -c $< -o $@
# The ROM starts the first 256 bytes if their checksum is right. They make flash fast.
$(BUILD)/boot2.o: $(SDK)/rp2040/boot_stage2/boot2_w25q080.S boot2.ld Makefile | $(BUILD)
	$(CROSS)gcc $(CPU) $(DEFINES) $(SDK_INCLUDE) -MMD -MP -MF $(BUILD)/boot2.d -MT $@ -nostdlib -Wl,-T,boot2.ld -Wl,-e,0 $< -o $(BUILD)/boot2.elf
	$(CROSS)objcopy -O binary $(BUILD)/boot2.elf $(BUILD)/boot2.bin
	python3 $(SDK)/rp2040/boot_stage2/pad_checksum -s 0xffffffff $(BUILD)/boot2.bin $(BUILD)/boot2.S
	$(CROSS)gcc $(CPU) -c $(BUILD)/boot2.S -o $@
$(BUILD):
	mkdir -p $@
$(ROOT)/build/base_image.c: $(wildcard $(ROOT)/lib/*.st $(ROOT)/src/*.[ch] $(ROOT)/tools/*.[ch])
	$(MAKE) -C $(ROOT) build/base_image.c

flash: $(BUILD)/firmware.bin
	@python3 flash.py 0x10000000 $<
flash-bundle:
	@python3 flash.py 0x10100000 $(BUNDLE)
erase-bundle:
	@mkdir -p $(BUILD) && printf '\377\377\377\377' > $(BUILD)/empty.bin
	@python3 flash.py 0x10100000 $(BUILD)/empty.bin
flash-board: | $(BUILD)
	@test -n "$(BOARD)" || { echo "which one? BOARD= one of: $(notdir $(basename $(wildcard $(ROOT)/boards/*.txt)))"; exit 1; }
	@$(MAKE) -s -C $(ROOT) build/mstc
	@$(ROOT)/build/mstc -t -o $(BUILD)/board.bin $(ROOT)/boards/$(BOARD).txt
	@python3 flash.py 0x10080000 $(BUILD)/board.bin
flash-device: | $(BUILD)
	@test -n "$(DEVICE)" || { echo "which one? DEVICE= a folder with a device.txt"; exit 1; }
	@$(MAKE) -s -C $(ROOT) build/mstc build/base.img
	@$(ROOT)/build/mstc -t -o $(BUILD)/board.bin $(DEVICE)
	@$(ROOT)/build/mstc -b $(ROOT)/build/base.img -o $(BUILD)/application.img $(DEVICE)
	@python3 flash.py 0x10080000 $(BUILD)/board.bin 0x10100000 $(BUILD)/application.img

clean:
	rm -rf $(BUILD)
.PHONY: all flash flash-device flash-board flash-bundle erase-bundle clean
-include $(OBJ:.o=.d)
