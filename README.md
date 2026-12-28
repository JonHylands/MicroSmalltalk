# Micro Smalltalk

A small, live Smalltalk for microcontrollers. The C core is portable and is
developed and tested on Linux first.

Design: https://claude.ai/artifact/25G3DkRfMS1RMekDxXEC1W

    make                        # everything, into build/
    make test                   # tests under AddressSanitizer and UBSan, in parallel
    ./build/mst                 # the prompt, on Linux
    ./build/mst build/lamps.img # the same, with an application

`mst` takes `-m` heap size in KB (default 256), `-o` object table entries (default
8192), `-s` for a safe boot that loads the application but runs none of it, and
`-r` to copy classes and method dictionaries to RAM. `-l` is for `mstlink`, see below.

## Applications

An application is a set of class files in Smalltalk-80 chunk format, by convention
one per class:

    "A pretend lamp."!

    Object subclass: #Lamp
        instanceVariableNames: 'name level'!

    !Lamp class methodsFor: 'instance creation'!
    named: aString
        ^self new setName: aString; yourself! !

    !Lamp methodsFor: 'switching'!
    on
        self dimTo: 100!

    off
        self dimTo: 0! !

A chunk ends with `!`, and a `!` that belongs to the text is doubled. Layout means
nothing. The files are read, not executed, and can hold only class definitions,
methods, comments, and declarations of globals: `Smalltalk at: #Lamps put: nil!`.
Give globals their values in a class-side `initialize`. Methods can be for any
class, so a file with just `!Integer methodsFor: 'x'!` extends a class of the
system. Categories stay in the files; the board does not know them. Build and run
it with

    ./build/mstc -b build/base.img -o app.img Lamp.st Main.st
    ./build/mst app.img

At every boot, each class that has a class method `initialize` gets sent it,
superclasses first. Then `Main start` runs in a process of its own, if there is a
class `Main`; the prompt works meanwhile. The
source of every method is in the bundle, compressed: `(Lamp >> #level) source`.
`mstc -x` leaves it out. `lib/` holds the base classes in the same format.

## Processes

    blinker := [[light toggle. Smalltalk wait: 500] repeat] fork
    gps := [[self position: gps nextLine] repeat] forkAt: 45

The rules are those of Smalltalk-80. The process with the highest priority runs,
and takes over at once when it stops waiting. Equals take turns only when one of
them waits, ends or sends `Processor yield`. Priorities go from 1 to 100. The
prompt has 50, and what it forks gets 40 unless told otherwise, so the prompt
stays usable whatever ordinary processes do.

| | |
| --- | --- |
| `aBlock fork`, `forkAt:`, `newProcess` | Answer the Process; `newProcess` waits for `resume` |
| `suspend`, `resume`, `terminate`, `priority:`, `name:` | |
| `state`, `error` | `#running #ready #sleeping #waiting #suspended #failed #terminated` |
| `Semaphore new`, `signal`, `wait` | First come, first served |
| `Semaphore forMutualExclusion`, `critical:` | One process at a time |
| `Smalltalk wait: 5 ms`, `(Delay for: 2 seconds) wait` | Others run meanwhile |
| `Processor processes`, `activeProcess`, `yield`, `terminateOthers` | |

An error that nobody handles stops only the process it happens in. It is reported, and the process stays
in `Processor processes` as `failed`, with its `error`; the last 8 are kept.
Ctrl-C stops what was typed at the prompt, not the other processes. But if one with a
higher priority keeps the prompt from running for half a second, it stops that one.

### Timers

    balance := Timer every: 5 ms do: [self balance]
    light := Timer after: 10 seconds do: [lamp low]

`stop`, `start`, `restart`, `period:`, `priority:`, `isRunning` and `error` are for
later. `light restart` makes it wait another 10 seconds, so `after:do:` is also
good for noticing that something has stopped coming.

- Ticks come at fixed times: every 5 ms means 200 in a second, however long the block
  takes. If it takes longer than that, the ticks it misses are left out.
- Each timer has its own process, so a block that waits holds up no other. But one
  that computes does hold up other timers: they all have priority 60 at first.
- An error in the block stops that timer, and is reported.
- They are good to about a millisecond, but garbage collections can delay a tick.

`ms`, `milliseconds`, `seconds`, `minutes`, `hours` and `days` answer whole
milliseconds: `1.5 seconds` is 1500. The largest is 12 days.

`[self run] ensure: [motor off]` turns the motor off however `run` ends: normally, by
`^`, by an error, by Ctrl-C or because the process is terminated. `ifCurtailed:` is for
all but the first. `critical:` uses it, so its semaphore is always released. The
cleanup block is ordinary code, and may wait. After an error it runs at once, since
nothing can resume a failed process, unless a debugger is connected (see below). `terminate` returns when the process has cleaned
up, or has to wait for something in doing so (`state` is `#terminating` then). A second
`terminate` does not wait. A reset or a crash of the VM cleans up nothing.

A garbage collection holds up all processes. The frequent ones, of new objects, are
short; one of everything is not.

## Exceptions

    [accel := i2c read: 6 from: 16r68 register: 16r3B]
        on: DeviceError
        do: [:e | Transcript show: e messageText; cr. e return: nil]

`on:do:` answers the value of its receiver, or of the handler block if an exception of
that class happens meanwhile. The handler runs before anything is unwound, so it can
decide:

| | |
| --- | --- |
| `e return: x`, `e return` | `on:do:` answers this. So does a handler that just ends, with its value |
| `e retry`, `e retryUsing: aBlock` | Start again |
| `e resume: x`, `e resume` | Go on after the `signal`, which answers this. Not for errors |
| `e pass`, `e outer` | Leave it to the next `on:do:`; `outer` comes back here if that resumes |
| `e messageText`, `description`, `class` | |

`ensure:` blocks run after that decision. What goes wrong in a handler is for the handlers
outside of its `on:do:`. `on: ZeroDivide, DeviceError do:` handles both. A handler belongs to
one process; it does not see errors of processes forked inside.

| Class | |
| --- | --- |
| `Error` | What stops a process if nobody handles it: `self error:`, and errors of the system |
| `ZeroDivide` | |
| `DeviceError` | A pin, bus or device does not do what it should. A wrong argument is a plain `Error` |
| `MessageNotUnderstood` | Has `message` and `receiver`, and can be resumed, with an answer |
| `Warning` | If nobody handles it, it is shown and `signal` answers nil |
| `Notification` | The same, but it is not shown |

`Error subclass: #MotorStalled` makes your own; `MotorStalled signal: 'left'` signals it.
`on: Error` also hides typing mistakes, so handle the narrowest class that will do.

After a stack overflow or "out of memory" there is no room for that, so everything up to
the `on:do:` is unwound first, and the handler runs then. Ctrl-C and `halt` cannot be
handled. With a debugger connected, only errors that nobody handles stop in it.

## Sensors, motors and other devices

    "I2C: any two pins"
    i2c := I2C scl: 9 sda: 8.                       "400 kHz; or add frequency: 100000"
    i2c scan.                                       "the addresses that answer"
    i2c byte: 0 to: 16r68 register: 16r6B.
    data := i2c read: 14 from: 16r68 register: 16r3B.
    data shortAt: 1 bigEndian: true.                "a signed number of two bytes"

    "SPI: the select pin is low during a transfer, or during: aBlock"
    spi := SPI sck: 12 mosi: 11 miso: 13 selectPin: 10 frequency: 8000000 mode: 0.
    spi read: 2 after: #[16r8F].
    spi write: #[1 2 3]; transfer: #[4 5].

    "Serial ports: input is collected in the background"
    gps := UART tx: 5 rx: 6 baud: 9600.
    gps write: 'hello'.
    line := gps nextLine.                           "only this process waits"
    bus := UART wire: #B10 baud: 1000000.           "one wire for both directions; STM32F405 only so far"
    bus := UART tx: #B10 rx: #B11 baud: 1000000 direction: #B9.

    "PWM and analog inputs"
    servo := PWM servo: 4. servo pulse: 1500.       "microseconds"
    motor := PWM pin: 7 frequency: 20000. motor duty: 300.  "of 1000"
    battery := AnalogInput pin: 10. battery millivolts.

    "Measured by the hardware in the background; STM32F405 only so far"
    wheel := Encoder a: #A0 b: #A1. wheel value.    "every edge counts; wheel reset"
    throttle := PulseInput servo: #A3.              "from an RC receiver"
    throttle width.                                 "microseconds, or nil if there is no signal"

On an RP2040 the hardware does I2C: the process that asks waits, and others run meanwhile. So code that
relies on nobody else running, such as an `update:` block, should read its sensors before that. Elsewhere, and on pins
that the hardware cannot use, `src/i2c.c` does it by switching pins, and nothing else runs meanwhile, as
always with SPI; reading 14 bytes at 400 kHz takes about half a millisecond. I2C needs
pull-up resistors, which most sensor boards have; those in the chip are too weak
for more than a quick try. A sensor that does not answer is a `DeviceError`, which
`on:do:` can handle (see "Exceptions"); `hasDeviceAt:` answers a Boolean instead.

`examples/imu` is a class for a real sensor, the ICM20948: acceleration, rotation and
magnetic field.
`examples/bno085` is another, for the BNO085, which sends its angles over a serial port.
`examples/range` is for two sensors that measure distances, the VL53L1X and the VL6180X.
Several can share a bus, if each has a pin for its shutdown input. The VL6180X has not been
tried yet with a real one.
Code for robots is elsewhere: a Bioloid bus and sensors in
[robot-common](https://github.com/JonHylands/robot-common), and a whole robot in
[crawler](https://github.com/JonHylands/crawler), in `smalltalk/`.

On the ESP32-S3 any free pin can do any of this, except that analog inputs are pins 1 to 20
without 19. Up to 8 pins can do PWM, with 4 different frequencies. On the STM32F405:

| | Pins |
| --- | --- |
| UART, tx and rx | A9 A10, B6 B7, A2 A3, B10 B11, C10 C11, A0 A1, C6 C7; up to 3 at once |
| SPI, sck mosi miso | A5 or B3, A7 or B5, A6 or B4; B10 or B13, B15 or C3, B14 or C2; C10 or B3, C12 or B5, C11 or B4 |
| PWM | A0 to A3; A6 A7 B0 B1 B4 B5; A8 A9 A10; B6 to B9; C6 to C9; B14 B15. Pins of one group have the same frequency |
| Analog | A0 to A7, B0, B1, C0 to C5 |
| Encoder, a b | A0 A1, A6 A7, B4 B5, B6 B7, C6 C7, A8 A9; or the other way round, to count the other way |
| PulseInput | A1 A2 A3 B3 B10 B11, and the pins for PWM |

A port with `wire:` sends and receives on its tx pin. With `direction:`, for a bus with buffers,
any free pin is high from just before the first byte until a few microseconds after the last. Neither hears
what it sends itself. `tests/half_duplex_on_board.py` tests both, with three wires.

A group of PWM pins shares one timer, and that can do only one of the last three things and PWM
at a time. A1, A2, A3, B3, B10 and B11 can measure pulses besides, but only one of each of A1 or B3,
A2 or B10, A3 or B11. So an encoder on A0 and A1, a receiver on A2 and A3, and servos on A6
and A7 go together.

A `PulseInput` measures to a microsecond, also when Smalltalk is busy. `servo:` ignores
pulses that are not between 800 and 2200 microseconds; `pin:` takes any, and
`pin:from:to:` has its own limits. `width`, `period`, `frequency` and `duty` answer nil if
no good pulse has come for 100 ms, or `timeout:`. The pin is pulled down, so that without a
cable there is no signal. An `Encoder` wraps after a billion edges in either direction;
its pins are pulled up.

The slowest SPI of the STM32F405 is 328 kHz on the first of those three groups and 164 kHz on the others;
asking for less is an error.

On the RP2040:

| | Pins |
| --- | --- |
| UART | any two; up to 2 at once. `direction:` works, `wire:` does not yet |
| I2C by the hardware, sda scl | an even pin and an odd one: 0, 4, 8, 12, 16, 20, 24 or 28 with 1, 5, 9, 13, 17, 21 or 25; 2, 6, 10, 14, 18, 22 or 26 with 3, 7, 11, 15, 19, 23 or 27. One pair from each list at once |
| SPI, sck mosi miso | 2, 6, 18 or 22 with 3, 7, 19 or 23 and 0, 4, 16 or 20; 10, 14 or 26 with 11, 15 or 27 and 8, 12, 24 or 28 |
| PWM | any. An even pin and the next have the same frequency, and pins 16 apart are the same channel |
| Analog | 26 to 29 |

Its serial ports are programs for its PIO, which switch the direction pin straight after the last stop bit, however busy
the processor is. `PulseInput`, `Encoder`, settings, files, the watchdog and the crash log do not work there yet.
Its pins are weakly pulled down after a reset. That may keep a sensor off that has such a pin on its shutdown input;
the classes in `robot-common` take care of that if you name the pin.

On Linux, `mst -v` shows what these would do; serial ports and SPI send everything
back, and there is one pretend I2C device, at 16r68 on SCL 8 and SDA 9.
`tests/buses_on_board.py` tests all of it on a board.

## Watchdog

    Watchdog timeout: 2 seconds.
    [self updateEverything. Watchdog feed. Smalltalk wait: 10] repeat.

From the first line on, the board restarts if it is not fed for that long: because the main loop has stopped
at an error, is stuck or does not get its turn, or because the firmware hangs. Feed it only from the main loop,
after the work is done. A process or timer just for feeding would go on when the main loop has stopped. Without that line there is
no watchdog. `Watchdog stop` ends it.
While the debugger holds up any process, at a `halt` or an error, the watchdog is paused, unless the firmware
hangs so badly that not even interrupts work. After that it has all of its time again.
STM32F405 only so far; on the ESP32 it is a `DeviceError`, and `CrashLog` is always empty.

## Boards

An application image runs on any chip. What differs from board to board is in a table in
flash, apart from the firmware and the application, so it stays when those are replaced:

    # Unexpected Maker TinyS3
    name = TinyS3
    neopixel = 18
    neopixelPower = 17
    button = 0              # BOOT

The names in it can be used wherever a pin is needed, `Pin output: #led`, and `Board at: #id`
answers the value of any of them, whatever it is for. The chip's own names, like `#B2`, come first: a table
cannot change them. `Board show` prints the table, and `Led new` is the light of the board, of either kind.

- `boards/` has the tables of some boards. A device (see below) adds names of its own, or replaces them.
- `button`: if this pin is low during a reset, or high if there is `buttonPressed = high`,
  the board starts without the application.
- Without a table everything works but these names.
- `mst -t` uses a table on Linux. `mstc -t -o file tables...` makes one.

## Settings and files

A program can save small values in the flash of its board, and has them again after the power was off:

    Settings at: #busId put: 132.
    Settings at: #busId ifAbsent: [140].
    Settings show.

A value is a number, a String, a Symbol, a ByteArray of up to 512 bytes, or a Boolean. Another firmware,
application or board table does not change them. STM32F405 only so far.

Longer texts go in files, which have names of their own:

    (File named: 'config.txt') contents: 'speed=40'.
    (File named: 'config.txt') contents.
    File show.

`Json` reads and writes such texts. An object is a `Dictionary` with Strings as keys, and a list is an Array:

    config := Json read: (File named: 'config.json') contents.
    config at: 'speed' put: 40.
    (File named: 'config.json') contents: (Json write: config).

What is not proper JSON is an error that says in which line and column. Whole numbers go up to 1073741823, and
larger ones are an error too. Others keep about 6 digits.

A file is always saved as a whole, in pieces of 256 bytes, so that other processes can run in between. It can
have up to 64 KB, but all files and settings share 128 KB, and what is replaced takes room until the board
starts again. About 60 KB in all is a good limit.

Saving stops everything else for a moment, usually less than a millisecond. Flash can only be erased in large
pieces, which takes a second or more, so that happens only at power-up, when half of the space (128 KB) is
used and an eighth is old. If the power fails while a value is being saved, the one from before is still there.

## Devices and projects

A device is one board with one job: a folder with its class files and a `device.txt`.

    # robot/head/device.txt
    name  = Robot head              # every device has another one
    board = WeActF405               # start with this table, from boards/
    path  = ../../common            # where to look for what it uses
    uses  = bus range/VL53L1X.st    # folders or class files, here or in the path
    id    = 131                     # anything else is for the table of the board
    button =                        # not on this one

A folder of such folders is a project. `mstc`, `mstlink` and `make flash-device` take a
device in place of class files:

    ./build/mstc -t -o head.tab robot/head                       # its table
    ./build/mstc -b build/base.img -o head.img robot/head        # its application
    ./build/mstlink robot/head
    ./build/mstlink -w 8001 robot                                # the whole project

Shared classes stay in one place and are not copied; those folders can be anywhere. `board = x` is
`x.txt` next to `device.txt`, in the path, or in `boards/`. A device has the classes of all it uses, and there
can be only one of each name. `mstlink` sends code only to a board whose table has the name of
the device, and whose chip is the one its board file says. So a new board needs its table first.
`smalltalk/stm32f405` in [crawler](https://github.com/JonHylands/crawler) is one, a whole robot.

## ESP32-S3

Needs ESP-IDF 5.5 and a board with 2 MB of flash and 2 MB of PSRAM or more.
Tried on a TinyS3 so far.

    . ~/esp/esp-idf/export.sh
    cd ports/esp32
    idf.py build flash                    # chips with quad PSRAM: 2 MB, and the TinyS3
    esptool.py write_flash 0x110000 ../../build/blink.img   # an application
    ../../build/mstc -t -o /tmp/board.bin ../../boards/TinyS3.txt
    esptool.py write_flash 0x1F0000 /tmp/board.bin          # the table of the board

Boards with octal PSRAM (usually 8 MB or more) need another build:

    idf.py -B build-octal -D SDKCONFIG=build-octal/sdkconfig \
        -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.octal" build flash

If the board runs something else that has taken over USB, hold BOOT and press RESET
first. The prompt is on the chip's own USB port (GPIO 19 and 20): connect with
`build/mstlink` or any serial terminal. Applications stay in flash across firmware updates, but have to be
rebuilt for the new firmware. Hold BOOT just after a reset to start without
the application, or another button if the table has one; that also happens after a crash.

    led := Pin output: 4. led high; toggle.
    light := NeoPixel pin: 18. light red: 20 green: 0 blue: 0; off.
    button := Pin inputPullUp: 0. button isLow
    Smalltalk wait: 500; milliseconds

On Linux, `mst -v` shows what these would do. The prompt works while an application
runs, so it can be changed on the fly:

    Blinker compile: 'blink led red: 20 green: 0 blue: 20. Smalltalk wait: 80. led off. Smalltalk wait: 80'
    Processor terminateOthers
    [Light run] fork

Changes made at the prompt last until the next reset. `mstlink` makes this easier.
The VM is one FreeRTOS task with core 1 to itself. A second task on core 0 reads
USB, so that Ctrl-C always gets through. Smalltalk processes are not FreeRTOS tasks. `tests/run_on_board.py` runs the test
snippets on a board that has no application.

## STM32F405

168 MHz, 1 MB of flash, 192 KB of RAM, of which about 90 KB are for objects. Tried on
a WeAct Core Board and an Adafruit Feather. Needs `gcc-arm-none-eabi` with newlib, and `dfu-util`.

    cd ports/stm32
    make flash                                      # boards with an 8 MHz crystal
    make flash HSE_MHZ=12                           # Adafruit Feather; pyboard 1.1, not tried
    make flash-bundle BUNDLE=../../build/blink.img  # an application (`make` in the main folder builds it)
    make flash-board BOARD=WeActF405                # the table of the board
    make flash-device DEVICE=path/to/device         # the table and application of a device
    make erase-bundle

The first time, get the board into its bootloader: hold BOOT0, and press RESET. A Feather has
no such button: connect its pin B0 to 3.3V, plug it in, and remove the wire after flashing. After that
`make flash` does it by itself, as long as nothing else uses the serial port: setting that to
1200 baud calls the bootloader, and a break restarts the board. With several boards, add `PORT=` and a
part of the name in `/dev/serial/by-id` of the one you mean. When you change
`HSE_MHZ`, run `make clean` first.

Pins have names, `Pin output: #B2`, or numbers, 16 per port, so that is 18. A11 and A12 are
USB, and A13 and A14 are kept for a debug probe. With the table of the WeAct
board, hold KEY during a reset to start without the application. That also happens after a
crash, or when the watchdog has restarted the board; press Ctrl-B to read why. Until something sets
them again, all pins are inputs then. Every crash is also kept in flash, with the method that was running:
`CrashLog show`. After the power was off the application starts as usual. Writing another application
or board table with `make flash-device` or `flash-board` empties the log.

There is no RTOS. Smalltalk is the main program, and everything about USB happens in
interrupts. The 64 KB of memory that only the processor can reach (CCM) hold the C stack,
the VM and the young objects. The C stack is at the bottom, where overflowing it causes a
fault, and 28 KB large; the deepest nesting the compiler accepts, coming from the
debugger, takes 27. Applications start at 512 KB in flash, and can have 256 KB. A method can have up to 8 KB of
source when it comes from `mstlink`.

## RP2040

200 MHz, 2 MB of flash, 264 KB of RAM, of which about 135 KB are for objects. Tried on a Raspberry Pi Pico.
Needs `gcc-arm-none-eabi` with newlib, and once, so that you may use the bootloader:

    sudo cp ports/rp2040/60-rp2040.rules /etc/udev/rules.d/ && sudo udevadm control --reload

    cd ports/rp2040
    make flash
    make flash-bundle BUNDLE=../../build/blink.img  # an application (`make` in the main folder builds it)
    make flash-board BOARD=Pico                     # the table of the board
    make flash-device DEVICE=path/to/device         # the table and application of a device
    make erase-bundle

The first time, hold BOOTSEL while you plug the board in. After that `make flash` does it by itself, in one or two
seconds; as on the STM32F405, 1200 baud calls the bootloader, a break restarts the board, and `PORT=` chooses one of several.
Firmware that fails to start three times in a row, which can take a minute, goes to the bootloader too.

Pins have numbers, or names: `Pin output: #GP25` is the light of a Pico. There is no
floating point hardware, and most of the firmware is read from flash through a small cache, so this chip is slow
for its clock; the interpreter runs from RAM. `SYS_MHZ=125` is the other speed. Flash is read
at 50 MHz, which suits all boards; on a Pico `FLASH_DIVIDER=2` makes that 100, and programs about a
tenth faster. Run `make clean` after changing either. Smalltalk has one of the two cores, and the other sleeps.

## Working on a running board: mstlink

    ./build/mstlink examples/blink

This compares the class files with what is on the board and sends the methods
that differ. After that it does so whenever a file is saved. The board compiles
each method in the middle of whatever it is doing: the next call uses the new
version, nothing restarts, and all objects are kept. New classes, changed
instance variables and deleted methods are carried over too. If there is a mistake
in a file, it is reported with its line, and nothing is sent.

It is also a terminal for the prompt, since only one program can use the port at
a time. Ctrl-X or Ctrl-] ends it. Give it all of the application's files or
folders: a method on the board that is in none of them gets removed.

Changes live in RAM. After a reset the board has what was flashed, and `mstlink`,
if it is running, sends the changes again. To keep them, build and flash the
application. A class-side `initialize` that is new or changed does not run until
the next boot.

What you compile at the board's own prompt is never silently overwritten. With `-p`
it is written into the class files; with `-f` it is discarded in favor of the
files. Without either, `mstlink` only says so, until you change that method in
its file as well.

Every change, in either direction, is first added to `changes.st`, in Smalltalk-80
chunk format (`-l` for another name). `-1` sends the changes once and exits, for use
in scripts and by other tools. With several boards on USB, `-d` chooses one by a part of
its name, such as `-d ESP` or `-d STM32`, or by its device.

The same works with a program running on Linux:

    ./build/mst -l 4000 build/blink.img
    ./build/mstlink -d localhost:4000 examples/blink      # in another terminal

A change is taken in at the next send or loop, or at once if everything is waiting.

These options are for the files in the board's flash (see Settings and files). `mstlink` then does only that, and exits:

    ./build/mstlink --files
    ./build/mstlink --put config.json
    ./build/mstlink --get config.json
    ./build/mstlink --remove config.json

They can be combined, and are carried out in order; `-d`, a device or a project chooses the board. The program on the board goes on
meanwhile, and has the new contents when it reads the file again. A `.json` file is checked first, by the same
classes as on the board. If there is a mistake, nothing is sent. `--get` does not replace a different file here, unless there is
an `-f` too.

## The class browser and debugger

    ./build/mstlink -w 8001 examples/blink

Then open http://localhost:8001. `mstlink` goes on doing everything else it does.

**Browser.** Classes, categories and methods, as usual; the chunk format does not show.
Accept (Ctrl-S) compiles the method. If that works, it goes into its class file and to
the board, and otherwise nothing changes. Class definitions are edited the same way, and
a new class gets its own file. Methods written in C show what they do, from
`tools/primitives.st`, and `<primitive>`. A class
shows its comment below its definition; in the file it is the `"comment"!` right in front of that. Methods added to base classes go to a file such as
`StringExtensions.st`. Senders are found by the look of the text. Files can still be
edited elsewhere; the page follows. A class can only be deleted by deleting its file.

**Devices.** With a project, the list at the top chooses the device. The browser shows the
code of that one only: its own classes, then those it shares, under the name of their folder. The title of a
shared class says which other devices of the project use it; if a change breaks one of those, you are told. A new
class is for this device, unless you choose a shared folder. The connection changes too, to the board
that is this device. Everything but running code also works without the board.

**Files.** The files in the board's flash. Text can be edited; a `.json` file with a mistake is not saved, and the cursor goes to the
mistake. If the program has saved the file since you opened it, you are asked first. "Save and restart" is for
programs that only read their files when they start; it also stops everything that moves. What you change here is only on this
board: Download it if it belongs with the code.

**Workspace.** Do it, print it or inspect it: the selection, or the line of the cursor.
Each runs in a process of its own, so an error in it can be debugged. Only one runs at a
time, and Stop ends it; Ctrl-C in the terminal does not. What it has forked goes on.
Global variables stay, temporary ones do not.

**Transcript.** What the board prints. Expand gives it the place of the browser.

The top right corner says what it is connected to, and on which port. Point at it for the
full name of the board and its version.

**Debugger.** A process that stops at an error or a `self halt` opens in it.

- While a debugger is connected, an error suspends its process where it happened,
  before any `ensure:` block runs, and so does `self halt`. All other processes run
  on. Without a debugger, `halt` is an error like any other.
- It shows the stack of any process, at the variables of each method and
  block, and the inside of every object, and evaluates code that uses and changes these
  variables.
- It suspends, resumes and terminates processes, steps into, over and out of a
  method, and restarts one. That is how to go on after an error: change the method,
  then "Accept and restart". Cleanup blocks of what was above it on the stack run first.
- When the page is closed, or "Stop at errors" is switched off, or `mstlink` has not
  been heard from for 10 seconds, processes that stand at an error clean up and fail, and halted ones go on. So
  `ensure: [motor off]` does not wait forever, but it does wait while you look.
  A motor that must not wait needs a time limit in its controller.
- What was typed at the prompt cannot be debugged, unless it is forked.
- A block only shows those variables of its surroundings that it uses.

The board stores nothing extra for this. Variable names and the current statement
are found by compiling the method's source again. `src/link.h` lists the requests, and
`tests/debug_on_board.py` shows them at work.

The page is only for this computer: `mstlink` listens on the local address, and refuses
requests that come from other web sites. Other users of the same computer are not kept
out.

## Status: milestone 8

Works: classes and metaclasses, instance variables, `super`, blocks with
captured variables and non-local return, inlined control structures, a method
cache, a compacting garbage collector, a small collection library, Ctrl-C, errors with a traceback.

    Object subclass: #Lamp instanceVariableNames: 'level'
    Lamp compile: 'level: n level := n'

Unfinished code continues on the next line. An empty line gives up, except
inside a string; Ctrl-C always does. Defining a class again changes it, and its
instances keep the variables that remain; plain `subclass:` leaves the variables
of an existing class alone. `doesNotUnderstand:`, `perform:`,
`respondsTo:` and two-way `become:` work as usual.

`Smalltalk garbageCollect` answers the free bytes; `Smalltalk bytesFree` and
`Smalltalk objectCount` are there too.

Not yet: class-side instance variables, one-way `becomeForward:`,
`allInstances`, `thisContext`, LargeIntegers, Fractions.

### Numbers

`1.5`, `2.5e-3`. A Float has about 6 digits. It is kept in the reference itself,
like a SmallInteger, so arithmetic makes no garbage. `7 / 2` is 3.5, but `6 / 2` is
the integer 3; `//` always rounds down. There are no infinities or NaNs: what
would be one, such as `-1 sqrt`, is an error. `sqrt`, `sin`, `arcTan:`, `ln`,
`raisedTo:`, `rounded`, `roundTo:`, `printShowingDecimalPlaces:` and
`'3.25' asNumber` are there. Angles are in radians; see `degreesToRadians`.

## Source

| File | Contents |
| --- | --- |
| `src/vm.h` | Object formats, bytecodes, VM structure, all interfaces |
| `src/objmem.c` | Object table, allocation, symbols, identity dictionaries |
| `src/gc.c` | Garbage collector |
| `src/interp.c` | Bytecode interpreter, sends, errors |
| `src/process.c` | Processes: scheduling, waiting, switching |
| `src/exceptions.c` | `on:do:` and `signal`; errors of the VM become exceptions |
| `src/prims.c` | Methods written in C |
| `src/compiler.c` | Tokenizer and compiler |
| `src/print.c` | `printString` |
| `src/classes.c` | Defining and changing classes |
| `src/image.c` | Loading images, reading source code |
| `src/api.c` | What a port uses: starting, evaluating, the REPL step |
| `src/hal.h`, `src/hal_linux.c` | What a port provides for pins and time; a fake for Linux |
| `src/link.c`, `src/link.h` | Requests from `mstlink`, and how they are packed |
| `src/debug.c` | Answers to the debugger |
| `src/bootstrap.c` | Making the kernel classes from nothing (host only) |
| `src/main_linux.c` | Linux front end |
| `tools/build.c`, `tools/mstc.c` | Turning class files into images (host only) |
| `tools/web.c`, `tools/page.html` | The web server in `mstlink`, and its page (host only) |
| `tools/mstlink.c` | Keeping a running board up to date, and its terminal (host only) |
| `lib/` | The base classes, in Smalltalk |
| `examples/lamps/` | A small application |
| `examples/blink/` | Blinks the light of a board with a table |
| `src/i2c.c` | I2C, by switching pins |
| `src/table.c` | The table of the board |
| `tools/device.c` | Devices: which classes and which table (host only) |
| `ports/port.c` | The prompt and starting up, the same for all boards |
| `ports/esp32/` | The ESP32-S3 port, an ESP-IDF project |
| `ports/usb_console.c`, `ports/c_library.c` | The prompt over USB, and what newlib needs, for the next two |
| `ports/stm32/` | The STM32F405 port. `third_party` has the parts of ST's and ARM's CMSIS headers that it needs, with their licenses |
| `ports/rp2040/` | The RP2040 port. `third_party` has the parts of Raspberry Pi's SDK 2.1.1 that it needs, with their licenses |
| `ports/third_party/` | The parts of TinyUSB 0.18 that both need |

## Decisions

- References are 32 bits on every platform. Low bits tag SmallIntegers (31-bit)
  and Characters; anything else is an object table index.
- Each object costs a table entry (4 bytes on a 32-bit chip) plus an 8-byte
  header.
- The bytecode set is our own, one byte per opcode and per operand. The
  comparison and arithmetic selectors have an integer fast path; `==` is
  inlined and never sent.
- Variables that a real block captures live in a heap environment (an Array
  linked to the enclosing one); all others stay on the stack. So a block can
  outlive its method without the method's frame moving to the heap.
- The compiler reads the source twice, first to find captured variables, then
  to generate code. There is no syntax tree.
- `^` in a block finds its method by frame index and id. If that method has
  already returned, it is an error.
- `ifTrue:`, `and:`, `ifNil:`, `whileTrue:`, `repeat`, `to:do:`, `timesRepeat:`
  and relatives compile to jumps when their blocks are literal. Otherwise they
  are ordinary messages, defined in `lib/`.
- `at:` and `at:put:` on Arrays skip the call to the primitive, but only once the
  method cache says that the primitive is what would run, so overriding them works.
  A comparison followed by a conditional jump is done in one step.
- The build for chips leaves the asserts out; the Linux build and the tests have them.
- The running process has the VM's one stack. When another takes over, the part in use
  is copied to an Array on the heap. So a waiting process takes about 100 bytes and 2
  table entries, and none needs a stack size. A switch takes 8 microseconds on an
  ESP32-S3. If nobody else can run, nothing is copied.
- Processes switch only after a send or at the end of a loop, when `vm->attention` is
  set: by a primitive that waits, the alarm for the next sleeper, a key, Ctrl-C or
  `mstlink`. That is one test, however many reasons there are.
- Unwinding for `ensure:` is not done in C. The VM drops the frames above the method
  `ensure:`, which then goes on as if its receiver had returned, evaluates its argument,
  and asks the VM to unwind further. So cleaning up can wait, switch or fail like any code.
- `on:do:` and `signal` are ordinary methods too. `signal` asks the VM which `on:do:`
  below it fits, and evaluates the handler on top of everything. Returning, resuming
  and retrying are all unwinding, to one frame or the other. An error in the VM only
  becomes an exception if something handles it; otherwise it costs nothing.
- An image is a heap written to a file. Objects refer to each other by table
  index, so it works at any address and is used in place, from flash. Booting
  fills in the object table and needs no heap. The first change to an object in
  flash copies that object to RAM (`om_unshare`).
- A bundle is linked on the host against one exact firmware image, and is refused
  by any other. After changing the firmware, build the bundle again.
- Changing a class keeps the class object. Instances get new bodies through the
  object table, and field numbers inside compiled methods are translated in
  place, so no source is needed. A method that used a removed variable reports
  an error until it is compiled again.
- The metaclass of the root inherits from `Class`. The root is `ProtoObject`,
  so `Object class superclass` is `ProtoObject class`.
- `new` does not send `initialize`.
- The collector marks, then slides the survivors together, so free memory is
  always one piece and allocation is a pointer bump. Small objects start out in a
  small memory of their own (`young_bytes`; on the ESP32-S3, 32 KB inside the chip).
  When that is full only it is collected, and what survives twice becomes old.
  Everything is collected only when the old objects need room, or by `Smalltalk
  garbageCollect`; that still takes a long time if there are many objects. Marking
  uses a small fixed stack; if it overflows, the
  objects still to be scanned are flagged, and found in the object table.
- Running code cannot use the last 1 KB and 32 objects, so that the prompt can
  still compile `big := nil` after running out of memory.
- Symbols are never collected.
- `om_store` is the only way to put a reference into an existing object (and
  `om_set_class` its class). They notice old objects that refer to young ones, so that
  collecting the young does not have to look at all the others. The list of those can
  hold 256; if there are more, the whole object table is searched for them once.

## Rules for C code

- Never hold a pointer into an object across an allocation; hold the oop. The
  collector moves bodies.
- If a C variable holds the only reference to an object, `push` it on the stack
  across any call that can allocate, including `intern`. Beware of two such
  calls as arguments of one function: C does not define their order.
- Before storing into an object that may not be new, call `om_unshare`; it may be
  in flash. It can collect, like an allocation. `om_store` checks.
- `compile:` reads its source in place, so it pins that String (`vm->pinned`).
- Stress mode (`gc_stress`) collects at every allocation and moves all objects
  to new memory, so AddressSanitizer catches mistakes with these rules. New
  primitives need a test that runs in it.
- Adding a bytecode means adding its length to `operand_bytes`, because changing a
  class walks the code of methods.
- `vm_error` does not return. Allocate before changing shared structures, so
  running out of memory cannot leave them half updated.

## Style

Smalltalk code is written as in `STYLE.md`.

## License

MIT, see `LICENSE`.
