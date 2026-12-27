#!/usr/bin/env python3
"""Test PWM, analog inputs, serial ports, SPI and I2C on a board.

    tests/buses_on_board.py [port] [wires]

An ESP32-S3 needs nothing connected: signals loop back inside the chip. On an
STM32F405 connect A0 to A1 and A6 to A7, and say `wires`; without them only
PWM and I2C are tested, with nothing on B6, B8 and B9. The ESP32-S3 uses pins 4 to 8."""
import sys

from run_on_board import Board

wires = "wires" in sys.argv
b = Board(*[a for a in sys.argv[1:] if a != "wires"][:1])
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


stm = b.stm32
pwm, other, scl, sda = ("#B6", "#B8", "#B8", "#B9") if stm else ("4", "5", "7", "8")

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
check(f"(Pin inputPullDown: {sda}) isHigh. (I2C scl: {scl} sda: {sda}) isThere: 104", "false", "I2C after other uses")

if stm and wires:
    uart = [("#A0", "#A1")]
    spi = [("#A5", "#A7", "#A6")]
elif not stm:
    uart = [("5", "5")]
    spi = [("6", "5", "5")]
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
    check(f"(SPI sck: {sck} mosi: {mosi} miso: {miso} select: nil frequency: 1000000 mode: 2) transfer: #[1 2 3]", "#[1 2 3]", "SPI, the first use in mode 2")
    for hz in (400000 if stm else 100000, 1000000, 10000000):
        for mode in range(4):
            check(f"s := SPI sck: {sck} mosi: {mosi} miso: {miso} select: nil frequency: {hz} mode: {mode}. s transfer: #[1 2 128 255 0 85]", "#[1 2 128 255 0 85]", f"SPI at {hz}, mode {mode}")
    if stm:  # its slowest is 328 kHz on these pins
        check(f"(SPI sck: {sck} mosi: {mosi} miso: {miso} select: nil frequency: 100000 mode: 0) read: 1", lambda g: "too low" in g, "SPI too slow for the chip")
    check("d := ByteArray new: 5000. 1 to: 5000 do: [:k | d at: k put: k * 7 \\\\ 256]. (s transfer: d) = d", "true", "SPI, 5000 bytes")
    check("s read: 3", "#[0 0 0]", "SPI read")
    # Devices with different modes on one bus: no wrong bytes, and the clock is at its idle level when a device is selected
    chip, line = ("#C0", "5") if stm else ("4", "6")
    b.ask(f"all := #(0 1 2 3) collect: [:mode | SPI sck: {sck} mosi: {mosi} miso: {miso} select: {chip} frequency: 1000000 mode: mode]. bad := 0")
    check("all do: [:x | all do: [:y | x transfer: #[17 34 51]. (y transfer: #[1 2 3 4]) = #[1 2 3 4] ifFalse: [bad := bad + 1]]]. bad", "0", "SPI, wrong bytes after changing the mode")
    check(f"all do: [:x | 1 to: 4 do: [:k | x transfer: #[17 34 51]. ((all at: k) during: [Smalltalk pinAt: {line}]) = (k > 2) ifFalse: [bad := bad + 1]]]. bad", "0", "SPI, wrong clock level when selected")
    check("t := Smalltalk microseconds. s write: d. Smalltalk microseconds - t", lambda g: g.isdigit() and int(g) < 20000, "SPI, 5000 bytes at 10 MHz, in us")

if stm and wires:
    b.ask("a := AnalogInput pin: #A1. o := Pin output: #A0")
    check("o high. Smalltalk wait: 1. a millivoltsOf: 20", near(3300, by=0.04), "analog, high")
    check("o low. Smalltalk wait: 1. a millivoltsOf: 20", near(0, plus=15), "analog, low")
    check("(PWM pin: #A0 frequency: 1000) duty: 250. n := m := 0. 2000 timesRepeat: [a value > 2000 ifTrue: [n := n + 1] ifFalse: [m := m + 1]]. n", near(500, by=0.1), "analog, watching PWM")
if not stm:
    b.ask("a := AnalogInput pin: 10")
    check("a millivolts", lambda g: g.isdigit() and int(g) < 3300, "analog: TinyS3's battery divider")
check("AnalogInput pin: %s" % ("#C6" if stm else "21"), lambda g: "not an analog pin" in g, "not an analog pin")

print(f"buses on the board: {checks} checks, {failures} failures")
sys.exit(failures != 0)
