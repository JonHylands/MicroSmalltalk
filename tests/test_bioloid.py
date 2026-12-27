#!/usr/bin/env python3
"""Test examples/bioloid with both ends in one program: tests/test_bioloid.py"""
import subprocess
import sys

IMAGE = "build/bioloid_test.img"


def packet(device, code, parameters=b"", spoil=0):
    body = bytes([device, len(parameters) + 2, code]) + bytes(parameters)
    return b"\xff\xff" + body + bytes([(~sum(body) + spoil) & 255])


def literal(data):
    return "#[" + " ".join(map(str, data)) + "]"


def exchange(data):
    """What the device answers to these bytes"""
    return f"Far read. Far write: {literal(data)}. Smalltalk wait: 15. Far read"


ID = 140
full = bytes(range(2)) * 120
tests = [
    # The bytes themselves
    (exchange(packet(ID, 1)), literal(packet(ID, 0))),
    (exchange(packet(ID, 2, [0, 4])), literal(packet(ID, 0, [13, 67, 2, 140]))),
    (exchange(packet(ID, 3, [46, 40, 236])), literal(packet(ID, 0))),
    ("{Got. Device signedAt: 46. Device signedAt: 47}", "((46 2) 40 -20)"),
    (exchange(packet(ID, 3, [48, 1])), literal(packet(ID, 8))),  # only to be read
    (exchange(packet(ID, 3, [47, 1, 1])), literal(packet(ID, 8))),
    ("Device signedAt: 47", "-20"),  # not even the first of them
    (exchange(packet(ID, 3, [79, 1, 1])), literal(packet(ID, 8))),
    (exchange(packet(ID, 3, [46])), literal(packet(ID, 8))),
    (exchange(packet(ID, 3)), literal(packet(ID, 8))),
    (exchange(packet(ID, 2, [0, 80])) + " size", "86"),
    (exchange(packet(ID, 2, [1, 80])), literal(packet(ID, 8))),
    (exchange(packet(ID, 2, [1, 0])), literal(packet(ID, 8))),
    (exchange(packet(ID, 2, [1])), literal(packet(ID, 8))),
    (exchange(packet(ID, 9)), literal(packet(ID, 64))),
    # The blocks for special addresses
    (exchange(packet(ID, 2, [100, 241])), literal(packet(ID, 0, [240] + [0] * 240))),
    (exchange(packet(ID, 2, [100, 242])), literal(packet(ID, 8))),
    (exchange(packet(ID, 3, [101, 5, 6, 7])), literal(packet(ID, 0))),
    ("Got", "#[5 6 7]"),
    (exchange(packet(ID, 3, bytes([101]) + full)), literal(packet(ID, 32))),
    ("Got = " + literal(full), "true"),
    # What it must not answer, and how it goes on
    (exchange(packet(7, 1)), "#[]"),
    (exchange(packet(ID, 1, spoil=1)), "#[]"),
    (exchange(packet(ID, 1)), literal(packet(ID, 0))),
    (exchange(b"\x00\xff\x01\xff\xff\xff" + packet(ID, 1)), literal(packet(ID, 0))),
    (exchange(packet(ID, 2, [0, 4])[:5]), "#[]"),  # the end is missing
    (exchange(packet(ID, 1) + packet(ID, 2, [2, 1])), literal(packet(ID, 0) + packet(ID, 0, [2]))),
    (exchange(b"\xff\xff\x8c\x01\x01"), "#[]"),  # an impossible length
    (exchange(packet(ID, 1)), literal(packet(ID, 0))),
    ("{Device packets > 20. Device errors}", "(true 3)"),
    ("Device read: 102 with: [:n | nil zork]. " + exchange(packet(ID, 2, [102, 1])), "Bioloid: UndefinedObject doesNotUnderstand: #zork\n#[]"),
    (exchange(packet(ID, 1)), literal(packet(ID, 0))),
    # Numbers
    ("Device longAt: 40 put: -2; longAt: 52 put: 1073741823; shortAt: 26 put: -850. {Device shortAt: 26. Device at: 41. Device at: 43. Device at: 55}", "(-850 255 255 63)"),
    # The master
    ("m := BioloidMaster on: Far. {m ping: 140. m ping: 141}", "(true false)"),
    ("m read: 4 from: 0 of: 140", "#[13 67 2 140]"),
    ("m write: #[9 8] to: 70 of: 140. m read: 2 from: 70 of: 140", "#[9 8]"),
    ("m write: #[9] to: 0 of: 140", "!device 140 reports error 8"),
    ("m read: 1 from: 0 of: 5", "!no answer from device 5"),
    ("(m read: 241 from: 100 of: 140) size", "241"),
    ("BioloidPacket id: 1 code: 1 parameters: (ByteArray new: 254)", "!room for 253"),
    # The bus must never see half an update
    ("bad := 0. p := [| k | k := 0. [Device update: [k := k + 1 \\\\ 200. 26 to: 40 do: [:i | Device at: i put: k]]] repeat] forkAt: 45. Smalltalk wait: 5. "
     "200 timesRepeat: [| b | b := m read: 15 from: 26 of: 140. (b sumFrom: 1 to: 15) = (15 * (b at: 1)) ifFalse: [bad := bad + 1]. Smalltalk wait: 1]. p terminate. bad", "0"),
]

if __name__ == "__main__":
    text = "".join(line + "\nTranscript show: '----'; cr\n" for line, _ in tests)
    run = subprocess.run(["build/mst", IMAGE], input=text, capture_output=True, text=True, timeout=60)
    got = [g.strip("\n") for g in run.stdout.split("----\na TranscriptStream\n")]
    failures = 0
    for (line, want), answer in zip(tests, got):
        good = answer.startswith("Error") and want[1:] in answer if want[0] == "!" else answer == want
        if not good:
            failures += 1
            print(f"FAIL {line[:300]}\n     expected: {want[:300]}\n     got: {answer[:300]}")
    if len(got) != len(tests) + 1:
        failures += 1
        print("FAIL number of answers", len(got), run.stderr[-500:])
    print(f"bioloid: {len(tests)} checks, {failures} failures")
    sys.exit(failures != 0)
