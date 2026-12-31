# ESP32-S3

What works on it is in the [README](../README.md#what-works-where).

## Flashing

Needs ESP-IDF 5.5, and a board with 4 MB of flash and 2 MB of PSRAM or more.

    . ~/esp/esp-idf/export.sh
    cd ports/esp32
    idf.py build flash                              # chips with quad PSRAM: 2 MB, and the TinyS3
    esptool.py write_flash 0x210000 ../../build/blink.img   # an application
    ../../build/mstc -t -o /tmp/board.bin ../../boards/TinyS3.txt
    esptool.py write_flash 0x2F0000 /tmp/board.bin          # the table of the board

Firmware from before 2027 had these two elsewhere, so both have to be flashed again after it. Settings and files are at 0x300000, and
the crash log is at 0x2F1000.

Boards with octal PSRAM (usually 8 MB or more) need another build:

    idf.py -B build-octal -D SDKCONFIG=build-octal/sdkconfig \
        -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.octal" build flash

This one has been tried on a Seeed XIAO ESP32-S3.

If the board runs something else that has taken over USB, hold BOOT and press RESET first, or hold BOOT while
plugging it in. If it still waits for a download after flashing, `esptool.py --after watchdog_reset chip_id` starts it. The prompt is on the chip's own USB port
(GPIO 19 and 20).

Hold BOOT just after a reset to start without the application, or another button if the table has one.

## Pins

Any free pin can do anything, except that analog inputs are pins 1 to 20 without 19. Up to 8 pins can do PWM, with 4 different
frequencies. After a very slow one, such as 5 Hz, several changes within 200 ms can take that long to show.

- I2C is done by the hardware for two buses at a time.
- `UART wire:` needs a pull-up resistor on the wire.
- Up to 6 pins can be a `PulseInput`, and there can be 4 of `Encoder`.
- Analog inputs from 11 on share their converter with the radio, and may fail while that is busy.

## How the port works

The VM is one FreeRTOS task with core 1 to itself. A second task on core 0 reads USB, so that Ctrl-C always gets
through. Smalltalk processes are not FreeRTOS tasks.

The radio, the network and encryption work on core 0 as well. They need memory inside the chip, so the VM leaves 140 KB of that alone, and has its
own tables and objects in PSRAM. With WiFi, Bluetooth and an encrypted connection at the same time about 25 KB are left.

`idf.py -D MST_TEST_HOOKS=1` makes a firmware for `tests/buses_on_board.py PORT hooks` and `tests/saved_on_board.py PORT crash`,
which can connect pins to each other and crash on purpose. It is not for anything else.
