#!/usr/bin/env python3
"""Test serial ports that share a wire: tests/half_duplex_on_board.py [port]

For an STM32F405 without an application, and three wires: B10-B6, B11-C6 and B9-B8. On an
Adafruit Feather those are TX-SCL, RX-D6 and D10-D9."""
import sys

from run_on_board import Board

b = Board(*sys.argv[1:2])
b.reset()
failures = checks = 0


def check(line, ok, what, limit=30):
    global failures, checks
    checks += 1
    got = b.ask(line, limit)
    good = ok(got) if callable(ok) else got == ok
    print(("ok   " if good else "FAIL ") + what + ": " + got[:150])
    failures += not good


def prepare(line):
    got = b.ask(line)
    if "Error" in got:
        sys.exit(f"{line}\n{got}")


def no_errors(got):  # (times, wrong, heard itself, average us, longest us)
    return got.startswith("(2000 0 0 ")


# `many` sends 8 bytes, and a process at the other end answers with 60 at once.
prepare("q := #[255 255 131 4 2 26 42 34]. a := ByteArray new: 60. 1 to: 60 do: [:i | a at: i put: i * 37 \\\\ 256]")
prepare("server := nil")
prepare("serve := [:in :out | server isNil ifFalse: [server terminate]. server := [[(in next: 8) = q ifTrue: [out write: a]] repeat] newProcess. server priority: Processor userInterruptPriority; resume]")
prepare("many := [:n :out :in | | bad own total worst t | bad := own := total := worst := 0. n timesRepeat: [in read. t := Smalltalk microseconds. out write: q. "
      "(in waitFor: 60 upTo: 20) ifFalse: [bad := bad + 1]. t := Smalltalk microseconds - t. total := total + t. worst := worst max: t. "
      "in available > 60 ifTrue: [own := own + 1]. in read = a ifFalse: [bad := bad + 1]]. {n. bad. own. total // n. worst}]")

for baud in (115200, 1000000):
    prepare(f"x := UART wire: #B10 baud: {baud}. y := UART wire: #B6 baud: {baud}. Smalltalk wait: 2. x read. y read. serve value: x value: x")
    check(f"many value: {200 if baud < 1000000 else 2000} value: y value: y", no_errors if baud == 1000000 else lambda g: g.startswith("(200 0 0 "), f"one wire, questions and answers at {baud}")
prepare("server terminate. server := nil. big := ByteArray new: 700. 1 to: 700 do: [:i | big at: i put: i * 7 \\\\ 256]")
check("r := nil. [r := y next: 700] fork. x write: big. Smalltalk wait: 20. {r = big. x available}", "(true 0)", "one wire, 700 bytes at once")
prepare("x close. y close")

# With a direction pin: how long it is high, measured by the hardware
prepare("d := UART tx: #B10 rx: #B11 baud: 1000000 direction: #B9. y := UART wire: #B6 baud: 1000000. z := UART tx: #C6 rx: #C7 baud: 1000000. Smalltalk wait: 2. y read")
prepare("p := PulseInput pin: #B8 from: 1 to: 60000")
for n in (1, 6, 60, 250):
    check(f"d write: (ByteArray new: {n}). Smalltalk wait: 5. d write: (ByteArray new: {n}). Smalltalk wait: 5. {{p width. y read size. Smalltalk pinAt: 25}}",
          lambda got, n=n: got.endswith(f" {2 * n} false)") and 0 <= int(got[1:].split()[0]) - 10 * n <= 6, f"the direction pin is high for {n} bytes, in us")
prepare("serve value: d value: d")
check("many value: 2000 value: z value: y", no_errors, "direction pin, questions and answers at 1000000")
check("d available", "0", "it did not hear itself")
print(f"half duplex on the board: {checks} checks, {failures} failures")
sys.exit(failures != 0)
