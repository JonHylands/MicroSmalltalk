#!/usr/bin/env python3
"""Test examples/range with made-up sensors: tests/test_range.py"""
import subprocess
import sys

tests = [
    # Two of one kind and one of the other, behind their shutdown pins, as on Crawler
    ("[Bus isNil] whileTrue: [Smalltalk wait: 1]. 0", "0"),  # until it has started
    ("Bus add: 16r29 power: (Pin output: 1); add: 16r29 power: (Pin output: 2); add: 16r29 power: (Pin output: 3). 0", "0"),
    ("Main far: (Bus registers: 1); far: (Bus registers: 2); near: (Bus registers: 3). 0", "0"),
    ("a := VL53L1X on: Bus address: 16r31 shutdown: 1. b := VL53L1X on: Bus address: 16r32 shutdown: 2. c := VL6180X on: Bus address: 16r30 shutdown: 3. 0", "0"),
    ("{Bus hasDeviceAt: 16r29. a distance. a isWorking}", "(false nil false)"),
    ("a update. a errors", "0"),  # it has not been started
    ("a start. b start. c start. {Bus addressOf: 1. Bus addressOf: 2. Bus addressOf: 3}", "(49 50 48)"),
    ("{a. b. c} do: [:each | each update]. {a distance. b distance. c distance. a isWorking}", "(700 700 45 true)"),
    ("a start. b start. c start. {Bus addressOf: 1. Bus addressOf: 2. Bus addressOf: 3}", "(49 50 48)"),  # again
    ("(Bus registers: 1) copyFrom: 16r5F to: 16r64", "#[0 81 7 0 110 5]"),
    ("{(Bus registers: 1) unsignedShortAt: 16r6D bigEndian: true. (Bus registers: 1) unsignedShortAt: 16r6F bigEndian: true}", f"({600*25*43//40 >> 16} {600*25*43//40 & 65535})"),
    # What it says about the measurement
    ("(Bus registers: 1) at: 16r8A put: 16r84. a update. {a distance. a isWorking. a status}", "(nil true 4)"),
    ("(Bus registers: 1) at: 16r8A put: 8. a update. a distance", "700"),
    ("(Bus registers: 3) at: 16r4E put: 16r61. c update. {c distance. c isWorking}", "(nil true)"),
    ("(Bus registers: 3) at: 16r4E put: 16rE0. c update. c distance", "0"),  # less than nothing
    ("Smalltalk wait: 260. {a distance. a isWorking}", "(nil false)"),
    # Settings
    ("(VL53L1X on: Bus) budget: 81 period: 100", "!no such budget"),
    ("a long; budget: 50 period: 10. a start. (Bus registers: 1) copyFrom: 16r5F to: 16r64", "#[0 173 15 0 198 13]"),
    ("(VL6180X on: Bus address: 16r31 shutdown: 1) start", "!this is not a VL6180X"),
    ("(VL53L1X on: Bus address: 16r40 shutdown: 9) start", "!no answer"),
    ("(Bus registers: 3) at: 1 put: 0. [c start] on: DeviceError do: [:e | nil]. {Bus hasDeviceAt: 16r30. Bus hasDeviceAt: 16r29. c isWorking}", "(false false false)"),  # out of the way
]

if __name__ == "__main__":
    text = "".join(line + "\nTranscript show: '----'; cr\n" for line, _ in tests)
    run = subprocess.run(["build/mst", "build/range_test.img"], input=text, capture_output=True, text=True, timeout=60)
    got = [g.strip("\n") for g in run.stdout.split("----\na TranscriptStream\n")]
    failures = 0
    for (line, want), answer in zip(tests, got):
        if not ("Error" in answer and want[1:] in answer if want[0] == "!" else answer == want):
            failures += 1
            print(f"FAIL {line}\n     expected: {want}\n     got: {answer[:300]}")
    if len(got) != len(tests) + 1:
        failures += 1
        print("FAIL number of answers", len(got), run.stderr[-500:])
    print(f"range: {len(tests)} checks, {failures} failures")
    sys.exit(failures != 0)
