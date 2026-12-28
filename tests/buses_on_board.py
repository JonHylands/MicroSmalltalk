#!/usr/bin/env python3
"""Test PWM, analog inputs, serial ports, SPI and I2C on a board.

    tests/buses_on_board.py [port] [wires]

An ESP32-S3 needs nothing connected: signals loop back inside the chip. On an
STM32F405 connect A0 to A1 and A6 to A7, and say `wires`; without them only
PWM and I2C are tested, with nothing on B6, B8 and B9. For encoders, and pulses on
more pins, connect A0 to A6 and A1 to A7 instead, and say `encoder`. The ESP32-S3 uses pins 4 to 8,
and an RP2040 pins 4 to 7 and 26, also with nothing connected."""
import sys

from run_on_board import Board

wires, encoder = "wires" in sys.argv, "encoder" in sys.argv
b = Board(*[a for a in sys.argv[1:] if a not in ("wires", "encoder")][:1])
b.reset()
failures = checks = 0


def check(line, ok, what):
    global failures, checks
    checks += 1
    got = b.ask(line, 20)
    good = ok(got) if callable(ok) else got == ok
    print(("ok   " if good else "FAIL ") + what + ": " + got[:150])
    failures += not good


def numbers(text):
    try:
        return [int(x) for x in text.strip("()").split()]
    except ValueError:
        return []


def near(*want, by=0.02, plus=3):
    return lambda got: len(numbers(got)) == len(want) and all(abs(g - w) <= w * by + plus for g, w in zip(numbers(got), want))


stm, rp = "STM32" in b.path, "RP2040" in b.path
pwm, other, scl, sda = ("#B6", "#B8", "#B8", "#B9") if stm else ("4", "5", "7", "6") if rp else ("4", "5", "7", "8")

# PWM: watch the pin itself. The period, and how long it is high
b.ask("n := m := 0")
b.ask("SmallInteger compile: 'edge: level [(Smalltalk pinAt: self) == level] whileTrue. [(Smalltalk pinAt: self) == level] whileFalse. ^Smalltalk microseconds'")
b.ask("SmallInteger compile: 'measure | a c d | a := self edge: true. 9 timesRepeat: [self edge: true]. c := self edge: true. d := self edge: false. ^{c - a // 10. d - c}'")
number = str(16 + 6) if stm else pwm
b.ask(f"p := PWM servo: {pwm}")
for us in (500, 1500, 2500):
    check(f"p pulse: {us}. Smalltalk wait: 40. {number} measure", near(20000, us, plus=12), f"servo pulse of {us} us")
check(f"p := PWM pin: {pwm} frequency: 200. p duty: 250. Smalltalk wait: 20. {number} measure", near(5000, 1250, plus=12), "a quarter at 200 Hz")
count = f"Smalltalk wait: 12. n := m := 0. 5000 timesRepeat: [(Smalltalk pinAt: {number}) ifTrue: [n := n + 1] ifFalse: [m := m + 1]]. n"
check(f"(PWM pin: {pwm} frequency: 20000) duty: 300. {count}", near(1500, by=0.1), "30% at 20 kHz")
check(f"(PWM pin: {pwm} frequency: 20000) duty: 1000. {count}", "5000", "always high")
check(f"(PWM pin: {pwm} frequency: 20000) duty: 0. {count}", "0", "always low")
check(f"p := PWM pin: {pwm} frequency: 100. p duty: 500. q := PWM pin: {other} frequency: 100. q duty: 100. p stop. {count}", "0", "stop")
check(f"(Pin output: {pwm}) high; isHigh", "true", "then an ordinary pin")

# I2C, with nothing there but the weak resistors in the chip
check(f"i := I2C scl: {scl} sda: {sda} frequency: 100000. i scan", "()", "I2C scan of an empty bus")
check(f"(Pin inputPullDown: {sda}) isHigh. (I2C scl: {scl} sda: {sda}) hasDeviceAt: 104", "false", "I2C after other uses")

def pulses(out, pin):
    b.ask(f"o := PWM servo: {out}. r := PulseInput servo: {pin}")
    check("Smalltalk wait: 50. {r width. r hasSignal}", "(nil false)", f"no pulses on {pin}")
    for us in (810, 1500, 2190):  # exactly 800 may measure 799, which is ignored
        check(f"o pulse: {us}. Smalltalk wait: 70. {{r width. r period. r duty}}", near(us, 20000, us // 20, by=0, plus=1), f"servo pulse of {us} us on {pin}")
    check("o pulse: 1234. Smalltalk wait: 70. o pulse: 700. Smalltalk wait: 60. r width", near(1234, by=0, plus=1), "a pulse that is too short is ignored")
    check("o stop. Smalltalk wait: 150. {r width. r period}", "(nil nil)", "the signal is gone")
    b.ask(f"r := PulseInput pin: {pin}. r timeout: 1000")
    for hz, us in ((5, 150000), (5, 70000), (100, 9990), (1000, 20), (10000, 50)):
        check(f"(PWM pin: {out} frequency: {hz}) pulse: {us}. Smalltalk wait: {3000 // hz + 20}. {{r width. r period}}", near(us, 1000000 // hz, by=0, plus=3), f"{us} us at {hz} Hz on {pin}")
    # A value for each millisecond, while the garbage collector and others are busy
    check(f"o := PWM pin: {out} frequency: 1000. o pulse: 321. Smalltalk wait: 5. n := m := 0. 3000 timesRepeat: [((r width between: 320 and: 322) and: [r period between: 999 and: 1001]) ifTrue: [n := n + 1] ifFalse: [m := m + 1]. Array new: 30]. {{n. m}}", "(3000 0)", "3000 readings")
    check(f"o stop. Pin input: {pin}. r width", lambda g: "something else" in g, "the pin has another use")


if stm:
    # All that a robot of Jon's needs, at once
    check("{Encoder a: #A0 b: #A1. PulseInput servo: #A2. PulseInput servo: #A3. PWM servo: #A6. PWM servo: #A7. UART tx: #B6 rx: #B7. UART tx: #C10 rx: #C11. UART tx: #C6 rx: #C7. I2C scl: #B10 sda: #B11} size", "9", "many devices at once")
    check("PWM servo: #A2", lambda g: "in use" in g, "PWM on a pin whose timer has an encoder")
    check("Encoder a: #A0 b: #A6", lambda g: "cannot read an encoder" in g, "an encoder on two timers")
    b.reset()
if stm and wires:
    pulses("#A0", "#A1")
if stm and encoder:
    pulses("#A7", "#A1")  # captured by timer 2
    pulses("#A0", "#A6")  # by timer 3, which has only 16 bits
    b.ask("SmallInteger compile: 'steps: p and: q | t | t := Smalltalk microseconds. self timesRepeat: [Smalltalk pin: p put: true. Smalltalk pin: q put: true. Smalltalk pin: p put: false. Smalltalk pin: q put: false]. ^Smalltalk microseconds - t'")
    for one, two, a, z in (("#A6", "#A7", "#A0", "#A1"), ("#A0", "#A1", "#A6", "#A7")):
        b.ask(f"Pin input: {a}. Pin input: {z}. (Pin output: {one}) low. (Pin output: {two}) low. e := Encoder a: {a} b: {z}")
        check(f"1000 steps: {one} and: {two}. e value", "4000", f"encoder on {a}, 4000 edges")
        check(f"1500 steps: {two} and: {one}. e value", "-2000", "and 6000 back")
        check(f"e reset. 40000 steps: {one} and: {two}. e value", "160000", "160,000 edges, without reading in between")
        check(f"40000 steps: {two} and: {one}. e value", "0", "and back")
        check(f"e value: -7. n := 0. 2000 timesRepeat: [1 steps: {two} and: {one}. n := n + 1. e value = (-7 - (4 * n)) ifFalse: [m := nil]]. e value", "-8007", "reading all the time")
        check(f"e := Encoder a: {z} b: {a}. 100 steps: {one} and: {two}. e value", "-400", "the pins exchanged")
        check(f"1000 steps: {one} and: {two}", lambda g: True, "4000 edges in this many us")
        b.ask(f"Pin input: {one}. Pin input: {two}. Pin input: {a}. Pin input: {z}")

if stm and wires:
    uart = [("#A0", "#A1")]
    spi = [("#A5", "#A7", "#A6")]
elif not stm:
    uart = [("5", "5")]
    spi = [] if rp else [("6", "5", "5")]  # an RP2040 cannot use one pin for both
else:
    uart = spi = []

for tx, rx in uart:
    for baud in (9600, 115200, 1000000):
        check(f"u := UART tx: {tx} rx: {rx} baud: {baud}. Smalltalk wait: 5. u read. u write: 'hello there'. (u next: 11) = #[104 101 108 108 111 32 116 104 101 114 101]", "true", f"UART at {baud}")
    b.ask("d := ByteArray new: 600. 1 to: 600 do: [:k | d at: k put: k * 7 \\\\ 256]. r := nil")
    check("[r := u next: 600] fork. u write: d. Smalltalk wait: 50. r = d", "true", "600 bytes, to a waiting process")
    check("[r := u nextLine] fork. Smalltalk wait: 5. u write: 'GPS,1'. Smalltalk wait: 5. x := r. u write: #[13 10]. Smalltalk wait: 5. {x = d. r}", "(true 'GPS,1')", "a line")
    check(f"u := UART tx: {tx} rx: {rx} baud: 9600. Smalltalk wait: 5. u read. t := Smalltalk microseconds. u write: 'abcdefghij'. u next: 10. Smalltalk microseconds - t", near(10417, by=0.05, plus=2500), "10 bytes at 9600 baud, in us")
    check("t := Smalltalk milliseconds. {u waitFor: 1 upTo: 50. Smalltalk milliseconds - t between: 49 and: 60}", "(false true)", "waiting in vain")
    check("u close. u next", lambda g: "not open" in g, "closed")

for sck, mosi, miso in spi:
    check(f"(SPI sck: {sck} mosi: {mosi} miso: {miso} selectPin: nil frequency: 1000000 mode: 2) transfer: #[1 2 3]", "#[1 2 3]", "SPI, the first use in mode 2")
    for hz in (400000 if stm else 100000, 1000000, 10000000):
        for mode in range(4):
            check(f"s := SPI sck: {sck} mosi: {mosi} miso: {miso} selectPin: nil frequency: {hz} mode: {mode}. s transfer: #[1 2 128 255 0 85]", "#[1 2 128 255 0 85]", f"SPI at {hz}, mode {mode}")
    if stm:  # its slowest is 328 kHz on these pins
        check(f"(SPI sck: {sck} mosi: {mosi} miso: {miso} selectPin: nil frequency: 100000 mode: 0) read: 1", lambda g: "too low" in g, "SPI too slow for the chip")
    check("d := ByteArray new: 5000. 1 to: 5000 do: [:k | d at: k put: k * 7 \\\\ 256]. (s transfer: d) = d", "true", "SPI, 5000 bytes")
    check("s read: 3", "#[0 0 0]", "SPI read")
    # Devices with different modes on one bus: no wrong bytes, and the clock is at its idle level when a device is selected
    chip, line = ("#C0", "5") if stm else ("4", "6")
    b.ask(f"all := #(0 1 2 3) collect: [:mode | SPI sck: {sck} mosi: {mosi} miso: {miso} selectPin: {chip} frequency: 1000000 mode: mode]. bad := 0")
    check("all do: [:x | all do: [:y | x transfer: #[17 34 51]. (y transfer: #[1 2 3 4]) = #[1 2 3 4] ifFalse: [bad := bad + 1]]]. bad", "0", "SPI, wrong bytes after changing the mode")
    check(f"all do: [:x | 1 to: 4 do: [:k | x transfer: #[17 34 51]. ((all at: k) during: [Smalltalk pinAt: {line}]) = (k > 2) ifFalse: [bad := bad + 1]]]. bad", "0", "SPI, wrong clock level when selected")
    check("t := Smalltalk microseconds. s write: d. Smalltalk microseconds - t", lambda g: g.isdigit() and int(g) < 20000, "SPI, 5000 bytes at 10 MHz, in us")

if stm and wires:
    b.ask("a := AnalogInput pin: #A1. o := Pin output: #A0")
    check("o high. Smalltalk wait: 1. a millivoltsOf: 20", near(3300, by=0.04), "analog, high")
    check("o low. Smalltalk wait: 1. a millivoltsOf: 20", near(0, plus=15), "analog, low")
    check("(PWM pin: #A0 frequency: 1000) duty: 250. n := m := 0. 2000 timesRepeat: [a value > 2000 ifTrue: [n := n + 1] ifFalse: [m := m + 1]]. n", near(500, by=0.1), "analog, watching PWM")
if rp:
    b.ask("a := AnalogInput pin: 29")
    check("a millivolts", near(1600, by=0.1), "analog: a third of the supply, on a Raspberry Pi Pico")
elif not stm:
    b.ask("a := AnalogInput pin: 10")
    check("a millivolts", lambda g: g.isdigit() and int(g) < 3300, "analog: TinyS3's battery divider")
check("AnalogInput pin: %s" % ("#C6" if stm else "21"), lambda g: "not an analog pin" in g, "not an analog pin")

print(f"buses on the board: {checks} checks, {failures} failures")
sys.exit(failures != 0)
