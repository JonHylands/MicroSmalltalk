# Micro Smalltalk

A small, live Smalltalk for microcontrollers. You change methods in your editor or in a browser while the
program runs on the board: nothing restarts, and all objects are kept. An error opens in a debugger, on
the board itself.

The core is portable C, developed and tested on Linux first. It runs on the ESP32-S3, the STM32F405 and
the RP2040.

- [Try it on Linux](#try-it-on-linux), [a first program](#a-first-program), [what works where](#what-works-where)
- The language: [applications](#applications), [the prompt](#the-prompt), [numbers](#numbers), [processes](#processes),
  [timers](#timers), [exceptions](#exceptions), [cleaning up](#cleaning-up)
- The board: [sensors, motors and other devices](#sensors-motors-and-other-devices), [settings and files](#settings-and-files),
  [watchdog and crash log](#watchdog-and-crash-log), [tables](#tables), [devices and projects](#devices-and-projects)
- Working on a running board: [mstlink](#mstlink), [the browser](#the-browser), [the debugger](#the-debugger)

For WiFi, the web, ESP-NOW and Bluetooth see [docs/network.md](docs/network.md).

How to flash each kind of board, and which of its pins can do what:
**[ESP32-S3](docs/esp32-s3.md)**, **[STM32F405](docs/stm32f405.md)**, **[RP2040](docs/rp2040.md)**.

For work on the VM itself there is [docs/internals.md](docs/internals.md), and [STYLE.md](STYLE.md) says how the Smalltalk code is written.
The first [design](https://claude.ai/artifact/25G3DkRfMS1RMekDxXEC1W) is a separate document.

## Try it on Linux

    make                        # everything, into build/
    make test                   # the tests, under AddressSanitizer and UBSan
    ./build/mst                 # the prompt
    ./build/mst build/lamps.img # the same, with an application

## A first program

`examples/blink` blinks the light of any board that has a table with its pins. This is what it does:

    led := Led new.
    [led on. Smalltalk wait: 125. led off. Smalltalk wait: 875] repeat

`make` builds it into `build/blink.img`. To put it on a WeAct STM32F405, for example, with its bootloader running:

    cd ports/stm32
    make flash                                      # the firmware
    make flash-board BOARD=WeActF405                # the table of the board
    make flash-bundle BUNDLE=../../build/blink.img  # the application

Then change it while it runs, in the browser or in your own editor:

    ./build/mstlink -w 8001 examples/blink          # and open http://localhost:8001

## What works where

| | ESP32-S3 | STM32F405 | RP2040 |
| --- | --- | --- | --- |
| Tried on | TinyS3 | WeAct Core Board, Adafruit Feather | Raspberry Pi Pico |
| Pins, NeoPixels, PWM, analog inputs, SPI | yes | yes | yes |
| I2C | by the hardware | by the hardware | by the hardware |
| Serial ports | yes | yes | yes |
| ... on one wire, `wire:` | yes | yes | |
| ... with a direction pin, `direction:` | yes | yes | yes |
| `Encoder`, `PulseInput` | yes | yes | |
| `Settings`, `File` | yes | yes | yes |
| `Watchdog`, `CrashLog` | yes | yes | |
| [Color displays](docs/displays.md), SPI with four data lines | yes | | |
| [Sound](docs/sound.md), I2S | yes | | |
| [WiFi, sockets, HTTP, ESP-NOW, Bluetooth](docs/network.md) | yes | | |

SPI has not been tried with a real device on the RP2040. What of the network has been tried is on
[its page](docs/network.md#tests).

Not in the language yet: class-side instance variables, `thisContext`, LargeIntegers, Fractions and Streams (`ReadStream`,
`WriteStream`).

## Applications

An application is a set of class files in Smalltalk-80 chunk format, by convention one per class:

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

- A chunk ends with `!`, and a `!` that belongs to the text is doubled. Layout means nothing.
- The files are read, not executed. They can hold only class definitions, methods, comments, and
  declarations of globals: `Smalltalk at: #Lamps put: nil!`. Give globals their values in a class-side `initialize`.
- Methods can be for any class, so a file with just `!Integer methodsFor: 'x'!` extends a class of the system.
  `lib/` holds the base classes in the same format.
- Categories stay in the files; the board does not know them.

Build and run it with

    ./build/mstc -b build/base.img -o app.img Lamp.st Main.st
    ./build/mst app.img

At every boot, each class that has a class method `initialize` gets sent it, superclasses first. Then `Main start`
runs in a process of its own, if there is a class `Main`.

The image has the source of every method, compressed: `(Lamp >> #level) source`. `mstc -x` leaves it out.
The same image runs on every chip, but only with firmware of the version it was built for. After changing the firmware, build it again.

Options of `mst`, the program for Linux:

| | |
| --- | --- |
| `-m` | Heap size in KB, 256 by default |
| `-o` | Entries in the object table, 8192 by default |
| `-s` | A safe boot: load the application, but run none of it |
| `-r` | Copy classes and method dictionaries to RAM |
| `-v` | Show what pins and buses would do |
| `-t` | Use the table of a board, made by `mstc -t` |
| `-l` | Listen for [mstlink](#mstlink) |

## The prompt

The prompt works while an application runs, so that can be changed on the fly:

    Object subclass: #Lamp instanceVariableNames: 'level'
    Lamp compile: 'level: n level := n'
    Processor terminateOthers
    [Light run] fork

Such changes last until the next reset; [mstlink](#mstlink) makes this easier.

- Unfinished code continues on the next line. An empty line gives up, except inside a string.
- Ctrl-C stops what was typed, or gives up unfinished code. It does not stop other processes, except one with a higher priority
  that has kept the prompt from running for half a second.
- Ctrl-B shows the version, the board and the free memory.
- Defining a class again changes it, and its instances keep the variables that remain. Plain `subclass:`
  leaves the variables of an existing class alone.
- `doesNotUnderstand:`, `perform:`, `respondsTo:` and two-way `become:` work as usual.
- Objects and classes can be looked into: `instVarAt:`, `instVarNamed:`, both also with `put:`, `allInstVarNames`,
  `compiledMethodAt:`, `lookupSelector:`, `subclasses`, `allInstances`, `Smalltalk allClasses` and others, in the categories
  `reflection`, `methods`, `hierarchy` and `instances`. `allInstances` collects everything first.
- `Smalltalk garbageCollect` answers the free bytes; there are also `Smalltalk bytesFree` and `objectCount`.

## Numbers

`1.5`, `2.5e-3`. A Float has about 6 digits. It is kept in the reference itself, like a SmallInteger, so arithmetic
makes no garbage. `7 / 2` is 3.5, but `6 / 2` is the integer 3; `//` always rounds down. There are no infinities or
NaNs: what would be one, such as `-1 sqrt`, is an error.

There are `sqrt`, `sin`, `arcTan:`, `ln`, `raisedTo:`, `rounded`, `roundTo:`, `printShowingDecimalPlaces:` and
`'3.25' asNumber`. Angles are in radians; see `degreesToRadians`.

`ms`, `milliseconds`, `seconds`, `minutes`, `hours` and `days` answer whole milliseconds: `1.5 seconds` is 1500. The largest is
12 days.

## Processes

    blinker := [[light toggle. Smalltalk wait: 500] repeat] fork
    gps := [[self position: gps nextLine] repeat] forkAt: 45

The rules are those of Smalltalk-80. The process with the highest priority runs, and takes over at once when it stops
waiting. Equals take turns only when one of them waits, ends or sends `Processor yield`. Priorities go from 1 to 100. The
prompt has 50, and what it forks gets 40 unless told otherwise, so the prompt stays usable whatever ordinary processes do.

| | |
| --- | --- |
| `aBlock fork`, `forkAt:`, `newProcess` | Answer the Process; `newProcess` waits for `resume` |
| `suspend`, `resume`, `terminate`, `priority:`, `name:` | |
| `state`, `error` | `#running #ready #sleeping #waiting #suspended #failed #terminating #terminated` |
| `Semaphore new`, `signal`, `wait` | First come, first served |
| `Semaphore forMutualExclusion`, `critical:` | One process at a time |
| `Smalltalk wait: 5 ms`, `(Delay for: 2 seconds) wait` | Others run meanwhile |
| `Processor processes`, `activeProcess`, `yield`, `terminateOthers` | |

An error that nobody handles stops only the process it happens in. It is reported, and the process stays in
`Processor processes` as `failed`, with its `error`; the last 8 are kept.

A garbage collection holds up all processes. The frequent ones, of new objects, are short; one of everything is not.

## Timers

    balance := Timer every: 5 ms do: [self balance]
    light := Timer after: 10 seconds do: [lamp low]

`stop`, `start`, `restart`, `period:`, `priority:`, `isRunning` and `error` are for later. `light restart` makes it wait
another 10 seconds, so `after:do:` is also good for noticing that something has stopped coming.

- Ticks come at fixed times: every 5 ms means 200 in a second, however long the block takes. If it takes longer than
  that, the ticks it misses are left out.
- Each timer has its own process, so a block that waits holds up no other. But one that computes does hold up other
  timers: they all have priority 60 at first.
- An error in the block stops that timer, and is reported.
- They are good to about a millisecond, but garbage collections can delay a tick.

## Exceptions

    [accel := i2c read: 6 from: 16r68 register: 16r3B]
        on: DeviceError
        do: [:e | Transcript show: e messageText; cr. e return: nil]

`on:do:` answers the value of its receiver, or of the handler block if an exception of that class happens meanwhile. The
handler runs before anything is unwound, so it can decide:

| | |
| --- | --- |
| `e return: x`, `e return` | `on:do:` answers this. So does a handler that just ends, with its value |
| `e retry`, `e retryUsing: aBlock` | Start again |
| `e resume: x`, `e resume` | Go on after the `signal`, which answers this. Not for errors |
| `e pass`, `e outer` | Leave it to the next `on:do:`; `outer` comes back here if that resumes |
| `e messageText`, `description`, `class` | |

| Class | |
| --- | --- |
| `Error` | What stops a process if nobody handles it: `self error:`, and errors of the system |
| `ZeroDivide` | |
| `DeviceError` | A pin, bus or device does not do what it should. A wrong argument is a plain `Error` |
| `MessageNotUnderstood` | Has `message` and `receiver`, and can be resumed, with an answer |
| `Warning` | If nobody handles it, it is shown and `signal` answers nil |
| `Notification` | The same, but it is not shown |

- `Error subclass: #MotorStalled` makes your own; `MotorStalled signal: 'left'` signals it.
- `on: ZeroDivide, DeviceError do:` handles both. `on: Error` also hides typing mistakes, so handle the narrowest
  class that will do.
- What goes wrong in a handler is for the handlers outside of its `on:do:`.
- A handler belongs to one process; it does not see errors of processes forked inside.
- After a stack overflow or "out of memory" there is no room to run the handler first, so everything up to the `on:do:` is
  unwound before it.
- Ctrl-C and `halt` cannot be handled.

## Cleaning up

`[self run] ensure: [motor off]` turns the motor off however `run` ends: normally, by `^`, by an error, by Ctrl-C or because
the process is terminated. `ifCurtailed:` is for all but the first. `critical:` uses `ensure:`, so its semaphore is always
released. A reset or a crash of the VM cleans up nothing.

- The cleanup block is ordinary code, and may wait. It runs after a handler has decided.
- After an error that nobody handles it runs at once, since nothing can resume a failed process, unless a
  [debugger](#the-debugger) is connected.
- `terminate` returns when the process has cleaned up, or has to wait for something in doing so (`state` is
  `#terminating` then). A second `terminate` does not wait.

## Sensors, motors and other devices

Which pins can do this depends on the chip: see its page.

### Pins and lights

    led := Pin output: 4. led high; toggle.
    button := Pin inputPullUp: 0. button isLow.
    light := NeoPixel pin: 18. light red: 20 green: 0 blue: 0; off.
    Led new on.                                     "the light of the board, if it has a table"

A pin is a number, or a name: of the chip, such as `#B2` or `#GP25`, or from the [table of the board](#tables),
such as `#led`.

### I2C

    i2c := I2C scl: 9 sda: 8.                       "400 kHz; or add frequency: 100000"
    i2c scan.                                       "the addresses that answer"
    i2c byte: 0 to: 16r68 register: 16r6B.
    data := i2c read: 14 from: 16r68 register: 16r3B.
    data shortAt: 1 bigEndian: true.                "a signed number of two bytes"

Any two pins will do. I2C needs pull-up resistors, which most sensor boards have; those in the chip are too weak for more than
a quick try. A sensor that does not answer is a `DeviceError` (see [Exceptions](#exceptions));
`hasDeviceAt:` answers a Boolean instead.

The hardware does the transfer, if it can use the pins: the process that asks waits, and others run meanwhile. So code
that relies on nobody else running should read its sensors before that. Otherwise `src/i2c.c` switches the pins, and
nothing else runs meanwhile; reading 14 bytes at 400 kHz takes about half a millisecond.

There are classes for some devices in `examples/`:

- `imu`: the ICM20948, for acceleration, rotation and magnetic field.
- `bno085`: the BNO085, which sends its angles over a serial port.
- `range`: the VL53L1X and the VL6180X, which measure distances. Several can share a bus, if each has a pin for its
  shutdown input. The VL6180X has not been tried with a real one.
- `display`: small OLED displays with an SSD1306, 128 x 32 or 128 x 64, for text, lines and pictures. Those with an SH1106 have not
  been tried.

Larger displays, with colors and touch, have [a page of their own](docs/displays.md).

### SPI

    spi := SPI sck: 12 mosi: 11 miso: 13 selectPin: 10 frequency: 8000000 mode: 0.
    spi read: 2 after: #[16r8F].
    spi write: #[1 2 3]; transfer: #[4 5].

The select pin is low during a transfer, or `during: aBlock`. Nothing else runs during a transfer.

### Serial ports

    gps := UART tx: 5 rx: 6 baud: 9600.
    gps write: 'hello'.
    line := gps nextLine.                           "only this process waits"

    bus := UART wire: #B10 baud: 1000000.           "one wire for both directions"
    bus := UART tx: #B10 rx: #B11 baud: 1000000 direction: #B9.

Input is collected in the background. The last two are for a bus that several devices share, and do not hear what they send
themselves. With `direction:`, for a bus with buffers, any free pin is high from just before the first byte until a few
microseconds after the last. `tests/half_duplex_on_board.py` tests both on an STM32F405, with three wires.

### PWM and analog inputs

    servo := PWM servo: 4. servo pulse: 1500.       "microseconds"
    motor := PWM pin: 7 frequency: 20000. motor duty: 300.  "of 1000"
    battery := AnalogInput pin: 10. battery millivolts.

### Pulses and encoders

    wheel := Encoder a: #A0 b: #A1. wheel value.    "every edge counts; wheel reset"
    throttle := PulseInput servo: #A3.              "from an RC receiver"
    throttle width.                                 "microseconds, or nil if there is no signal"

The hardware measures these in the background, also when Smalltalk is busy.

- A `PulseInput` measures to a microsecond. `servo:` ignores pulses that are not between 800 and 2200 microseconds; `pin:` takes any, and
  `pin:from:to:` has its own limits.
- Its `width`, `period`, `frequency` and `duty` answer nil if no good pulse has come for 100 ms, or `timeout:`. The pin is pulled
  down, so that without a cable there is no signal.
- An `Encoder` wraps after a billion edges in either direction; its pins are pulled up.

### Tests, and without a board

On Linux, `mst -v` shows what all of this would do. Serial ports and SPI send everything back there, and there is one pretend I2C
device, at 16r68 on SCL 8 and SDA 9. On a board, `tests/buses_on_board.py` tests it, and
`tests/run_on_board.py` the language; the board should have no application then.

## Settings and files

A program can save small values in the flash of its board, and has them again after the power was off:

    Settings at: #busId put: 132.
    Settings at: #busId ifAbsent: [140].
    Settings show.

A value is a number, a String, a Symbol, a ByteArray of up to 512 bytes, or a Boolean. Longer texts go in files, which have names of
their own:

    (File named: 'config.txt') contents: 'speed=40'.
    (File named: 'config.txt') contents.
    File show.

`Json` reads and writes such texts. An object is a `Dictionary` with Strings as keys, and a list is an Array:

    config := Json read: (File named: 'config.json') contents.
    config at: 'speed' put: 40.
    (File named: 'config.json') contents: (Json write: config).
    Json writeLine: config      "all in one line, for messages"

What is not proper JSON is an error that says in which line and column. Whole numbers go up to 1073741823, and larger ones are an
error too. Others keep about 6 digits.

From the computer, use [mstlink](#files-on-the-board) or the Files tab of its browser. Another firmware,
application or board table does not change settings and files.

- A file is always saved as a whole, in pieces of 256 bytes, so that other processes can run in between.
- A file can have up to 64 KB, but all files and settings share 128 KB, and what is replaced takes room until the board starts again.
  About 60 KB in all is a good limit.
- Saving stops everything else for a moment, usually less than a millisecond. Erasing takes a second or more, so that happens only
  at power-up, when half of the space is used and an eighth is old.
- If the power fails while a value is being saved, the one from before is still there.

## Watchdog and crash log

    Watchdog timeout: 2 seconds.
    [self updateEverything. Watchdog feed. Smalltalk wait: 10] repeat.

From the first line on, the board restarts if it is not fed for that long: because the main loop has stopped at an error, is stuck
or does not get its turn, or because the firmware hangs. `Watchdog stop` ends it.

Feed it only from the main loop, after the work is done. A process or timer just for feeding would go on when the main loop has stopped.

While the debugger holds up any process, the watchdog is paused, unless the firmware hangs so badly that not even
interrupts work. After that it has all of its time again.

After a crash, or a restart by the watchdog, the board starts [without the application](#starting-without-the-application);
press Ctrl-B to read why. Every crash is also kept in flash, with the method that was running: `CrashLog show`.

## Tables

A board has three things in its flash: the firmware, the table of its pins, and an application. Each can be replaced without the
others, but an application has to be built again for new firmware. What differs from board to board is in the table, so one
application runs on all of them:

    # Unexpected Maker TinyS3
    name = TinyS3
    neopixel = 18
    neopixelPower = 17
    button = 0              # BOOT

The names in it can be used wherever a pin is needed, `Pin output: #led`, and `Board at: #id` answers the value of any of them,
whatever it is for. `Board show` prints the table.

- `boards/` has the tables of some boards. Without a table everything works but these names.
- The chip's own names, like `#B2`, come first: a table cannot change them.
- `led` or `neopixel` is what `Led new` uses.
- `button`: if this pin is low during a reset, or high if there is `buttonPressed = high`, the board starts without the application.
- `mstc -t -o file tables...` makes a table for flash, or for `mst -t` on Linux.

### Starting without the application

Hold the button of the board during a reset. Its table says which that is: KEY on a WeAct, for example. The same happens after a
crash, or when the watchdog has restarted the board. After the power was off, the application starts as usual.

## Devices and projects

A device is one board with one job: a folder with its class files and a `device.txt`.

    # robot/head/device.txt
    name  = Robot head              # every device has another one
    board = WeActF405               # start with this table, from boards/
    path  = ../../common            # where to look for what it uses
    uses  = bus range/VL53L1X.st    # folders or class files, here or in the path
    id    = 131                     # anything else is for the table of the board
    button =                        # not on this one

A folder of such folders is a project. `mstc`, `mstlink` and `make flash-device` take a device in place of class files:

    ./build/mstc -t -o head.tab robot/head                       # its table
    ./build/mstc -b build/base.img -o head.img robot/head        # its application
    ./build/mstlink robot/head
    ./build/mstlink -w 8001 robot                                # the whole project

- Shared classes stay in one place and are not copied; those folders can be anywhere. A device has the classes of all it uses, and there
  can be only one of each name.
- `board = x` is `x.txt` next to `device.txt`, in the path, or in `boards/`. The device adds names of its own, or replaces them.
- `mstlink` sends code only to a board whose table has the name of the device, and whose chip is the one its board file says.
  So a new board needs its table first.

`smalltalk/stm32f405` in [crawler](https://github.com/JonHylands/crawler) is an example, a whole robot.

## mstlink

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

### Files on the board

These options are for the [files in the board's flash](#settings-and-files). `mstlink` then does only that, and exits:

    ./build/mstlink --files
    ./build/mstlink --put config.json
    ./build/mstlink --get config.json
    ./build/mstlink --remove config.json

They can be combined, and are carried out in order; `-d`, a device or a project chooses the board. The program on the board goes on
meanwhile, and has the new contents when it reads the file again. A `.json` file is checked first, by the same
classes as on the board. If there is a mistake, nothing is sent. `--get` does not replace a different file here, unless there is
an `-f` too.

## The browser

    ./build/mstlink -w 8001 examples/blink

Then open http://localhost:8001. `mstlink` goes on doing everything else it does.

The page is only for this computer: `mstlink` listens on the local address, and refuses
requests that come from other web sites. Other users of the same computer are not kept
out.

### Code

Classes, categories and methods, as usual; the chunk format does not show.
Accept (Ctrl-S) compiles the method. If that works, it goes into its class file and to
the board, and otherwise nothing changes. Class definitions are edited the same way, and
a new class gets its own file. Methods written in C show what they do, from
`tools/primitives.st`, and `<primitive>`. A class
shows its comment below its definition; in the file it is the `"comment"!` right in front of that. Methods added to base classes go to a file such as
`StringExtensions.st`. Senders are found by the look of the text. Files can still be
edited elsewhere; the page follows. A class can only be deleted by deleting its file.

### Devices

With a project, the list at the top chooses the device. The browser shows the
code of that one only: its own classes, then those it shares, under the name of their folder. The title of a
shared class says which other devices of the project use it; if a change breaks one of those, you are told. A new
class is for this device, unless you choose a shared folder. The connection changes too, to the board
that is this device. Everything but running code also works without the board.

### Files

The files in the board's flash. Text can be edited; a `.json` file with a mistake is not saved, and the cursor goes to the
mistake. If the program has saved the file since you opened it, you are asked first. "Save and restart" is for
programs that only read their files when they start; it also stops everything that moves. What you change here is only on this
board: Download it if it belongs with the code.

### Workspace

Do it, print it or inspect it: the selection, or the line of the cursor.
Each runs in a process of its own, so an error in it can be debugged. Only one runs at a
time, and Stop ends it; Ctrl-C in the terminal does not. What it has forked goes on.
Global variables stay, temporary ones do not.

### Transcript

What the board prints. Expand gives it the place of the browser.

The top right corner says what it is connected to, and on which port. Point at it for the
full name of the board and its version.

## The debugger

A process that stops at an error or a `self halt` opens in it.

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

## Related projects

- [robot-common](https://github.com/JonHylands/robot-common): code that robots share, such as a Bioloid bus and sensors.
- [crawler](https://github.com/JonHylands/crawler): a whole robot, in `smalltalk/`.

## License

MIT, see `LICENSE`. The parts of other projects in `ports/`, `display/` and `src/third_party/` have their own licenses with them.
