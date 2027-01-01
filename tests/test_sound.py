#!/usr/bin/env python3
"""Test Sound and Speaker, with the made-up hardware of Linux: make run-sound"""
import re
import subprocess
import sys

tests = [
    ("s := Sound tone: 1000 for: 20. {s samples size. s duration}", "(640 20)"),
    # A sine: 16 samples for each turn, and zero at both ends
    ("s := Sound tone: 1000 for: 20 volume: 100. b := s samples. n := [:i | (b unsignedShortAt: i * 2 + 1 bigEndian: false)]. {n value: 0. n value: 164. n value: 172. n value: 168. n value: 319}", "(0 32767 32769 0 0)"),
    ("(Sound silence: 10) samples = (ByteArray new: 320)", "true"),
    ("s := (Sound tone: 500 for: 10) , (Sound silence: 5). s duration", "15"),
    ("Sound tone: 30000 for: 5", "!frequency must be 0 to 20000"), ("Sound tone: 500 for: 5 volume: 101", "!volume must be"),
    ("Smalltalk tone: 3 hertz: 1 rate: 16000 volume: 1", "!"), ("Smalltalk tone: (ByteArray new: 3) hertz: 9 rate: 16000 volume: 100", "#[0 0 0]"),
    ("Smalltalk tone: (ByteArray new: 0) hertz: 9 rate: 16000 volume: 100", "#[]"), ("Smalltalk tone: #[1 2 3 4] hertz: 9 rate: 1 volume: 100", "!sample rate"),
    ("Smalltalk soundOn: #(1 2 3)", "!three pins"), ("Smalltalk soundOn: #(1 2 3 8000)", "!sample rate"), ("Smalltalk soundOn: #(1 2 900 16000)", "!pins cannot"),
    ("Smalltalk sound: #[1 2] from: 1", "0"), ("Smalltalk sound: #[1 2] from: 4", "!out of bounds"), ("Smalltalk sound: #[1 2] from: 0", "!out of bounds"),
    # Playing, in parts that fit
    ("p := Speaker clock: 1 frame: 2 data: 3. p play: (Sound silence: 300). Smalltalk wait: 20. p isPlaying", "[sound on 1 2 3 at 16000][sound: 4096 bytes]true"),
    ("Smalltalk wait: 200. p isPlaying", "[sound: 4096 bytes][sound: 1408 bytes]false"),
    ("p play: (Sound silence: 300). p play: (Sound silence: 10). Smalltalk wait: 120. p isPlaying", "[sound: 320 bytes]false"),
    ("s := Sound silence: 200. p play: s. p play: s. Smalltalk wait: 120. p isPlaying", "[sound: 4096 bytes][sound: 2304 bytes]false"),
    ("p play: s. Smalltalk wait: 20. p stop. Smalltalk wait: 120. p isPlaying", "[sound: 4096 bytes]false"),
    ("p play: s. Smalltalk wait: 20. p play: (Sound silence: 10). Smalltalk wait: 120. p isPlaying", "[sound: 4096 bytes][sound: 320 bytes]false"),
    ("p play: s. Smalltalk wait: 20. p switchOff. Smalltalk wait: 120. 1", "[sound: 4096 bytes][sound off]1"),
    ("p play: (Sound silence: 10). Smalltalk wait: 10. 1", "[sound on 1 2 3 at 16000][sound: 320 bytes]1"),
]

if __name__ == "__main__":
    names = "sbvnp"
    text = "".join(f"{line}\nTranscript show: '----'; cr\n" for line in [f"{n} := nil" for n in names] + [line for line, _ in tests])
    run = subprocess.run(["build/mst", "-v", *sys.argv[1:], "build/sound_test.img"], input=text, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=100)
    got = [re.sub(r"\n", "", g) for g in run.stdout.replace("a TranscriptStream\n", "").split("----\n")][len(names):]
    failures = int(len(got) != len(tests) + 1)
    for (line, want), answer in zip(tests, got):
        if not ("Error" in answer and want[1:] in answer if want[0] == "!" else answer == want):
            failures += 1
            print(f"FAIL {line}\n     expected: {want}\n     got:      {answer[:500]}")
    print(f"sound: {len(tests)} checks, {failures} failures")
    sys.exit(failures != 0)
