#!/usr/bin/env python3
"""Test on a board what is kept in flash, the watchdog and the crash log:

    tests/saved_on_board.py [port] [crash]

It restarts the board several times, and needs one without an application. `crash` is for an
ESP32-S3 with the firmware that `idf.py -D MST_TEST_HOOKS=1` makes, which can crash on purpose."""
import sys
import time

from run_on_board import Board

b = Board(*[a for a in sys.argv[1:] if a != "crash"][:1])
b.reset()
failures = checks = 0


def check(line, ok, what, limit=20):
    global failures, checks
    checks += 1
    got = b.ask(line, limit)
    good = ok(got) if callable(ok) else got == ok
    print(("ok   " if good else "FAIL ") + what + ": " + got[:150])
    failures += not good


def restarts(line, seconds=4):
    """Send a line that restarts the board, and connect again."""
    b.port.write(line.encode() + b"\r")
    time.sleep(seconds)
    b.port.close()
    for _ in range(50):
        try:
            b.open()
            break
        except OSError:
            time.sleep(0.1)
    b.port.write(b"\x03")
    b.read()
    b.port.write(b"\x02")
    return b.read()


b.ask("Settings remove: #tested. (File named: 'test.txt') remove")
check("Settings at: #tested put: 132. Settings at: #half put: 1.5. Settings at: #name put: 'Pico'. Settings at: #on put: true. Settings at: #tested", "132", "settings")
b.ask("x := String new: 5000. 1 to: 5000 do: [:i | x at: i put: (i * 7 \\\\ 95 + 32) asCharacter]")
check("t := Smalltalk milliseconds. (File named: 'test.txt') contents: x. Smalltalk milliseconds - t", lambda g: g.isdigit() and int(g) < 1000, "a file of 5000 bytes, in ms")
check("(File named: 'test.txt') contents = x", "true", "it is there")
b.reset()
b.ask("x := String new: 5000. 1 to: 5000 do: [:i | x at: i put: (i * 7 \\\\ 95 + 32) asCharacter]")
check("{Settings at: #tested. Settings at: #half. Settings at: #name. Settings at: #on}", "(132 1.5 'Pico' true)", "settings after a restart")
check("(File named: 'test.txt') contents = x", "true", "the file after a restart")
# Fill it up and restart, which makes room
check("n := 0. [[n := n + 1. (File named: 'test.txt') contents: x , n printString. n < 200] whileTrue] on: DeviceError do: [:e | e return: nil]. n between: 15 and: 40", "true", "until it is full", 60)
b.reset()
check("(File named: 'test.txt') contents: 'short'. (File named: 'test.txt') contents", "'short'", "there is room again after a restart")
check("Settings at: #tested", "132", "and the settings are still there")
b.ask("#(#tested #half #name #on) do: [:s | Settings remove: s]. (File named: 'test.txt') remove")
check("{Settings at: #tested ifAbsent: ['none']. (File named: 'test.txt') exists}", "('none' false)", "removed")

b.ask("last := 0. [(Smalltalk crashAt: last + 1) notNil] whileTrue: [last := last + 1]. Settings at: #crashes put: last")
newest = "last := 0. [(Smalltalk crashAt: last + 1) notNil] whileTrue: [last := last + 1]. {last - (Settings at: #crashes). Smalltalk crashAt: last}"
check("Watchdog timeout: 200. 20 timesRepeat: [Smalltalk wait: 50. Watchdog feed]. Watchdog stop. Smalltalk wait: 400. 'alive'", "'alive'", "a watchdog that is fed, and then stopped")
b.ask("Object subclass: #Stuck instanceVariableNames: ''")
b.ask("Stuck compile: 'forever [true] whileTrue: [3 + 4]'")
header = restarts("Watchdog timeout: 300. Stuck new forever")
check(newest, lambda g: g.startswith("(1 'the watchdog was not fed for 300 ms in Stuck>>forever"), "the watchdog restarts it, and says why")
if "crash" in sys.argv:
    for number, (pin, what) in enumerate((("#crash000", "a bad address"), ("#crash001", "interrupts off for ever")), 2):
        b.ask("Object subclass: #Stuck instanceVariableNames: ''")
        b.ask(f"Stuck compile: 'crash Smalltalk pinAt: {pin}'")
        restarts("Stuck new crash", 5)
        check(newest, lambda g: g.startswith(f"({number} 'the firmware crashed (") and "Stuck>>crash" in g, what)
b.ask("Settings remove: #crashes")
print(f"kept in flash on the board: {checks} checks, {failures} failures")
sys.exit(failures != 0)
