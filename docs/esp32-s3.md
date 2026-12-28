# ESP32-S3

What works on it is in the [README](../README.md#what-works-where).

## Flashing

Needs ESP-IDF 5.5, and a board with 2 MB of flash and 2 MB of PSRAM or more.

    . ~/esp/esp-idf/export.sh
    cd ports/esp32
    idf.py build flash                              # chips with quad PSRAM: 2 MB, and the TinyS3
    esptool.py write_flash 0x110000 ../../build/blink.img   # an application
    ../../build/mstc -t -o /tmp/board.bin ../../boards/TinyS3.txt
    esptool.py write_flash 0x1F0000 /tmp/board.bin          # the table of the board

Boards with octal PSRAM (usually 8 MB or more) need another build:

    idf.py -B build-octal -D SDKCONFIG=build-octal/sdkconfig \
        -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.octal" build flash

If the board runs something else that has taken over USB, hold BOOT and press RESET first. The prompt is on the chip's own USB port
(GPIO 19 and 20).

Hold BOOT just after a reset to start without the application, or another button if the table has one.

## Pins

Any free pin can do anything, except that analog inputs are pins 1 to 20 without 19. Up to 8 pins can do PWM, with 4 different
frequencies.

## How the port works

The VM is one FreeRTOS task with core 1 to itself. A second task on core 0 reads USB, so that Ctrl-C always gets
through. Smalltalk processes are not FreeRTOS tasks.
