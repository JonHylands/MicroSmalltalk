#!/usr/bin/env python3
"""Test examples/display with a made-up display: tests/test_display.py"""
import subprocess
import sys

A = ["..#...", ".#.#..", "#...#.", "#...#.", "#####.", "#...#.", "#...#.", "......"]


def picture(rows):
    return "\n".join(rows)


def seen(lines, width, first=0):
    return f"d show. Bus show: {lines} from: {first} width: {width}. nil"


tests = [  # what to do, and the answer; nil answers print nothing
    ("[Bus isNil] whileTrue: [Smalltalk wait: 1]. d := Display on: Bus width: 128 height: 32. d start. Bus isOn", "true"),
    ("d text: 'AA' x: 0 y: 0. " + seen(8, 12), picture([r + r for r in A])),
    ("d clear; text: 'A' x: 3 y: 5. " + seen(16, 12), picture(["." * 12] * 5 + ["..." + r + "..." for r in A] + ["." * 12] * 3)),
    ("d clear; text: 'A' x: 0 y: 0 size: 2. " + seen(16, 12), picture([x for r in A for x in ["".join(c + c for c in r)] * 2])),
    # Letters replace what is there, and nothing beside them
    ("d fillX: 0 y: 0 width: 12 height: 16 isLit: true; text: 'A' x: 3 y: 4. " + seen(16, 12), picture(["#" * 12] * 4 + ["###" + r + "###" for r in A] + ["#" * 12] * 4)),
    ("d clear; fillX: 2 y: 6 width: 3 height: 5 isLit: true. " + seen(12, 8), picture(["." * 8] * 6 + ["..###..."] * 5 + ["." * 8])),
    ("d fillX: 3 y: 7 width: 1 height: 3 isLit: false. " + seen(12, 8), picture(["." * 8] * 6 + ["..###..."] + ["..#.#..."] * 3 + ["..###...", "." * 8])),
    ("d clear; frameX: 0 y: 0 width: 5 height: 4; lineFromX: 7 y: 0 toX: 7 y: 0; lineFromX: 11 y: 0 toX: 8 y: 3. " + seen(4, 12), picture(["#####..#...#", "#...#.....#.", "#...#....#..", "#####...#..."])),
    ("d clear; bitmap: #[1 2 4 8 16 32] width: 3 x: 1 y: 0. " + seen(16, 5), picture([".#...", "..#..", "...#.", "." * 5, "." * 5, "." * 5, "." * 5, "." * 5, "." * 5, "." * 5, "." * 5, ".#...", "..#..", "...#.", "." * 5, "." * 5])),
    ("d clear; x: 5 y: 9 isLit: true. {d isLitX: 5 y: 9. d isLitX: 5 y: 8. d isLitX: 5 y: 32. d x: 5 y: 9 isLit: false; isLitX: 5 y: 9}", "(true false false false)"),
    # Outside there is nothing to draw on, and nothing goes wrong
    ("d clear; text: 'AAAA' x: -9 y: -3; text: 'AAA' x: 120 y: 28 size: 3; x: -1 y: 0 isLit: true; lineFromX: -5 y: -5 toX: 200 y: 90. d text: (String with: 200 asCharacter) x: 0 y: 0. 0", "0"),
    ("d clear; text: 'A' x: 0 y: -4. " + seen(8, 6), picture(A[4:] + ["." * 6] * 4)),
    ("d clear; text: 'A' x: 0 y: 28. d show. Bus show: 32 from: 0 width: 6. nil", picture(["." * 6] * 28 + A[:4])),
    # The other chip
    ("d := Display on: Bus width: 128 height: 64. d useSH1106; start; text: 'A' x: 0 y: 0. " + seen(8, 6, 2), picture(A)),
    ("(Display on: Bus address: 16r3D width: 128 height: 64) start", "!no answer"),
]

if __name__ == "__main__":
    text = "".join(line + "\nTranscript show: '----'; cr\n" for line, _ in tests)
    run = subprocess.run(["build/mst", "build/display_test.img"], input=text, capture_output=True, text=True, timeout=60)
    got = [g.strip("\n") for g in run.stdout.split("----\na TranscriptStream\n")]
    failures = 0
    for (line, want), answer in zip(tests, got):
        if answer.endswith("\nnil"):
            answer = answer[:-4]
        if not ("Error" in answer and want[1:] in answer if want[0] == "!" else answer == want):
            failures += 1
            print(f"FAIL {line}\n     expected:\n{want}\n     got:\n{answer[:900]}")
    if len(got) != len(tests) + 1:
        failures += 1
        print("FAIL number of answers", len(got), run.stderr[-500:])
    print(f"display: {len(tests)} checks, {failures} failures")
    sys.exit(failures != 0)
