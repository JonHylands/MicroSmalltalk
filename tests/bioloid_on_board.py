#!/usr/bin/env python3
"""Test the Bioloid bus on a real wire: tests/bioloid_on_board.py PORT

For an STM32F405 with build/bioloid.img, and two wires: B6-C11 and B7-C10. The device is on
B6 and B7 as always, and another serial port of the same board asks it."""
import sys
from run_on_board import Board

SETUP = [
    "m := BioloidMaster on: (UART tx: #C10 rx: #C11 baud: 921600). m ping: 140",
    "Device allowWriting: 60 to: 79. Device read: 100 with: [:n | (ByteArray new: n) at: 1 put: n - 1; yourself]. got := nil. Device write: 101 with: [:b | got := b. true]. 0",
    "many := [:n :block | | t worst total bad | worst := total := bad := 0. n timesRepeat: [t := Smalltalk microseconds. [block value] on: Error do: [:e | bad := bad + 1]. t := Smalltalk microseconds - t. total := total + t. worst := worst max: t]. {n. bad. total // n. worst}]. 0",
]
RUNS = [  # what, how often, the block
    ("read 42 bytes", 3000, "(m read: 42 from: 26 of: 140) size = 42 ifFalse: [nil zork]"),
    ("write 2 bytes", 3000, "m write: #[40 236] to: 60 of: 140"),
    ("write, then read back", 1500, "k := k + 1 \\\\ 200. m write: (ByteArray with: k) to: 61 of: 140. (m read: 1 from: 61 of: 140) first = k ifFalse: [nil zork]"),
    ("read 241 bytes", 1000, "(m read: 241 from: 100 of: 140) first = 240 ifFalse: [nil zork]"),
    ("write 240 bytes", 1000, "m write: big to: 101 of: 140. got = big ifFalse: [nil zork]"),
]

if __name__ == "__main__":
    board = Board(sys.argv[1])
    board.reset()
    failures = 0
    answers = [board.ask(line) for line in SETUP]
    if answers[0] != "true":
        sys.exit(f"no answer from the device: are the wires in? ({answers[0]})")
    board.ask("k := 0. big := ByteArray new: 240. 1 to: 240 do: [:i | big at: i put: 256 - i]. 0")
    for what, n, block in RUNS:
        got = board.ask(f"many value: {n} value: [{block}]", 60)
        print(f"{what}: {got}  (times, failed, average us, longest us)")
        failures += not got.startswith(f"({n} 0 ")
    print("device:", board.ask("{Device packets. Device errors}"), "packets, errors")
    print(f"bioloid on a wire: {failures} failures")
    sys.exit(failures != 0)
