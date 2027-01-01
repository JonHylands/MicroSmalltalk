#!/usr/bin/env python3
"""Test display/, with made-up hardware: tests/test_canvas.py [mst]"""
import random
import subprocess
import sys

MST = sys.argv[1] if len(sys.argv) > 1 else "build/mst"
W = "16rFFFFFF"
SHOW = " Main show: c. nil"


def rows(*r):
    return "\n".join(r)


def new(width, height):
    return f"c := Canvas width: {width} height: {height}. "


# A JPEG picture of 16 x 16 red pixels
RED = "#[" + " ".join(map(str, bytes.fromhex(
    "ffd8ffe000104a46494600010100000100010000ffdb0043000101010101010101010101010101010101010101010101010101010101010101010101"
    "0101010101010101010101010101010101010101010101010101010101ffdb0043010101010101010101010101010101010101010101010101010101"
    "0101010101010101010101010101010101010101010101010101010101010101010101010101ffc00011080010001003011100021101031101ffc400"
    "1500010100000000000000000000000000000009ffc40014100100000000000000000000000000000000ffc400160101010100000000000000000000"
    "00000000090affc40014110100000000000000000000000000000000ffda000c03010002110311003f008be94edfc00000ffd9"))) + "]"

tests = [  # what to do, and the answer; ! is an error with that text
    (new(4, 2) + "c fillX: 1 y: 0 width: 2 height: 1 color: 16rFF0000; fillX: 3 y: 1 width: 9 height: 9 color: 16r0000FF." + SHOW, rows(".rr.", "...b")),
    (new(3, 2) + "c fill: 16r00FF00." + SHOW, rows("ggg", "ggg")),
    (new(3, 3) + "c fillX: -5 y: -5 width: 6 height: 7 color: 16rFFFFFF." + SHOW, rows("#..", "#..", "...")),
    (new(3, 3) + "c fillX: 1 y: 1 width: 0 height: 2 color: 16rFFFFFF; fillX: 1 y: 1 width: -1 height: 2 color: 16rFFFFFF." + SHOW, rows("...", "...", "...")),
    # A line one pixel thick, with whole numbers, is sharp.
    (new(6, 3) + f"c lineFromX: 1 y: 1 toX: 4 y: 1 width: 1 color: {W}." + SHOW, rows("......", ".####.", "......")),
    (new(3, 5) + f"c lineFromX: 1 y: 3 toX: 1 y: 1 width: 1 color: {W}." + SHOW, rows("...", ".#.", ".#.", ".#.", "...")),
    (new(3, 3) + f"c lineFromX: 1 y: 1 toX: 1 y: 1 width: 1 color: {W}." + SHOW, rows("...", ".#.", "...")),
    (new(5, 5) + f"c lineFromX: 0 y: 0 toX: 4 y: 4 width: 1 color: {W}. " + "Main show: c. (c pixels at: 1) > 0", rows("#+...", "+#+..", ".+#+.", "..+#+", "...+#", "true")),
    (new(7, 7) + f"c diskX: 3 y: 3 radius: 2.5 color: {W}." + SHOW, rows(".......", ".++#++.", ".+###+.", ".#####.", ".+###+.", ".++#++.", ".......")),
    (new(9, 9) + f"c circleX: 4 y: 4 radius: 4 width: 1 color: {W}. (c pixels at: 4 * 18 + 9) = 0", "true"),
    # Quarters go clockwise from the top; the edges through the middle are smooth.
    (new(9, 9) + f"c arcX: 4 y: 4 radius: 4 width: 4 from: 0 sweep: 90 color: {W}. " + "#(#(6 2) #(6 6) #(2 6) #(2 2)) collect: [:p | (c pixels at: (p at: 2) * 9 + (p at: 1) * 2 + 1) > 0]", "(true false false false)"),
    (new(9, 9) + f"c arcX: 4 y: 4 radius: 4 width: 4 from: 0 sweep: -90 color: {W}. " + "#(#(6 2) #(6 6) #(2 6) #(2 2)) collect: [:p | (c pixels at: (p at: 2) * 9 + (p at: 1) * 2 + 1) > 0]", "(false false false true)"),
    (new(9, 9) + f"c arcX: 4 y: 4 radius: 4 width: 4 from: 90 sweep: 270 color: {W}. " + "#(#(6 2) #(6 6) #(2 6) #(2 2)) collect: [:p | (c pixels at: (p at: 2) * 9 + (p at: 1) * 2 + 1) > 0]", "(false true true true)"),
    # Round ends reach half the width farther.
    (new(9, 9) + f"c arcX: 4 y: 4 radius: 4 width: 2 from: 90 sweep: 90 color: {W}. a := (c pixels at: 3 * 9 + 7 * 2 + 1). c roundArcX: 4 y: 4 radius: 4 width: 2 from: 90 sweep: 90 color: {W}. " + "{a. (c pixels at: 3 * 9 + 7 * 2 + 1) > a}", "(0 true)"),
    (new(6, 5) + f"c triangleX: 0 y: 0 x: 4 y: 0 x: 0 y: 4 color: {W}. c triangleX: 5 y: 4 x: 5 y: 4 x: 5 y: 1 color: {W}. Main show: c. (c pixels at: 1 * 12 + 3)", rows("+++++.", "+##+..", "+#+...", "++....", "+.....", "255")),
    # Colors that cover only a part
    (new(3, 1) + "c fill: 16rFFFFFF; fillX: 0 y: 0 width: 1 height: 1 color: #(0 100); fillX: 1 y: 0 width: 1 height: 1 color: #(0 0); fillX: 2 y: 0 width: 1 height: 1 color: #(0 50). Main show: c. c pixels unsignedShortAt: 5 bigEndian: true", rows(".#+", str(16 << 11 | 32 << 5 | 16))),
    ("c fill: #(0 101)", "!0 to 100 percent"),
    ("c fill: #(0 50 50)", "!a color is"),
    (new(2, 3) + "c fillX: 0 y: 0 width: 2 height: 3 from: 16rFFFFFF to: 0. (Main nameOf: (c pixels unsignedShortAt: 1 bigEndian: true)) , (Main nameOf: (c pixels unsignedShortAt: 9 bigEndian: true))", "'#.'"),
    # Pictures: a red one of 16 x 16
    (new(4, 3) + f"c jpeg: {RED} x: 2 y: 1. Main show: c. Main nameOf: 16rF800", rows("....", "..rr", "..rr", "'r'")),
    (new(4, 3) + f"c jpeg: {RED} x: -14 y: -14; jpeg: {RED} x: 99 y: 99." + SHOW, rows("rr..", "rr..", "....")),
    ("c jpeg: #[1 2 3] x: 0 y: 0", "!not a JPEG"),
    (f"Smalltalk canvas: c canvas at: #(0 0) jpeg: {RED} workspace: (ByteArray new: 100)", "!more room"),
    # Copying, also within one canvas, both ways
    (new(4, 2) + "c fillX: 0 y: 0 width: 1 height: 1 color: 16rFF0000; fillX: 1 y: 0 width: 1 height: 1 color: 16r00FF00; draw: c x: 1 y: 1; draw: c x: 1 y: 0 left: 0 top: 0 width: 3 height: 1." + SHOW, rows("rrg.", ".rg.")),
    (new(3, 3) + "d := Canvas width: 2 height: 2. d fill: 16r0000FF. c draw: d x: -1 y: 2; draw: d x: 2 y: -1; draw: d x: 9 y: 9." + SHOW, rows("..b", "...", "b..")),
    # Text
    (new(60, 30) + f"c text: 'l' x: 0 y: 0 font: Fonts small color: {W}. n := 0. 0 to: 59 do: [:x | (c pixels at: 8 * 120 + (x * 2) + 1) > 0 ifTrue: [n := n + 1]]. n", "3"),
    ("{c widthOf: '' font: Fonts small. (c widthOf: 'ab' font: Fonts small) = ((c widthOf: 'a' font: Fonts small) + (c widthOf: 'b' font: Fonts small)). (c widthOf: 'abc' font: Fonts digits). (c heightOf: Fonts digits) > 60}", "(0 true 0 true)"),
    (new(9, 9) + f"c text: 'Wg' x: -6 y: -8 font: Fonts large color: {W}; text: '09' x: 5 y: 5 font: Fonts digits color: {W}. 0", "0"),
    # Mistakes
    ("c fill: 16r1000000", "!a color is"),
    ("c fillX: nil y: 0 width: 1 height: 1 color: 0", "!expected numbers"),
    ("c fillX: 1000000 y: 0 width: 1 height: 1 color: 0", "!too far away"),
    ("Smalltalk canvas: {#[1 2 3]. 1. 1} rectangle: #(0 0 1 1) color: 0", "!not a canvas"),
    ("Smalltalk canvas: {nil. 1. 1} rectangle: #(0 0 1 1) color: 0", "!not a canvas"),
    ("Smalltalk canvas: 7 rectangle: #(0 0 1 1) color: 0", "!not a canvas"),
    ("c text: 'a' x: 0 y: 0 font: #[9 97 1 9 0 0 9 9 0 0 11] color: 0", "!not a font"),
    ("c text: 'a' x: 0 y: 0 font: #[9 97] color: 0", "!not a font"),
    ("c text: 5 x: 0 y: 0 font: Fonts small color: 0", "!expected a String"),
    # A literal is not changed by drawing on a copy of it in memory, and does not crash.
    ("p := #[0 0 0 0]. Smalltalk canvas: {p. 2. 1} rectangle: #(1 0 1 1) color: 16rFFFFFF. p", "#[0 0 255 255]"),
    # The pin expander goes on with what is there, and changes one pin.
    ("e := PinExpander on: Bus. e pin: 1 put: 0. Bus registers", "(0 253 0 253)"),
    ("e pin: 1 put: 1; pin: 1 put: 1; pin: 0 put: 0. Bus registers", "(0 254 0 252)"),
    ("Bus byte: 2 to: 32 register: 0. {e isHigh: 1. e isHigh: 0}", "(true false)"),
    # The touch panel starts in steps, and tells what the first finger does.
    ("t := SPD2010Touch on: Bus. Seen := #(). t whenDown: [:x :y | Seen := Seen , {#down. x. y}]; whenMoved: [:x :y | Seen := Seen , {#moved. x. y}]; whenUp: [:x :y | Seen := Seen , {#up. x. y}]. t check; check; check. Bus log", "(2 4 80 70 2 2)"),
    ("Bus report: #[0 0 0 0 1 44 200 16 50 0]. t check. {Seen. t fingers}", "((#down 300 200) ((300 200 50)))"),
    ("Bus report: #[0 0 0 0 1 44 200 16 50 0]. t check. Bus report: #[0 0 0 0 1 45 200 16 50 0 2 1 2 1 9 0]. t check. {Seen. t fingers}", "((#down 300 200 #moved 301 200) ((301 200 50) (1 258 9)))"),
    ("Bus report: #[0 0 0 0 1 45 200 16 0 0]. t check; check. {Seen. t fingers}", "((#down 300 200 #moved 301 200 #up 301 200) ())"),
    # It may miss when a finger leaves. Then there is nothing new, and the next touch must count again.
    ("Seen := #(). Bus report: #[0 0 0 0 1 44 200 16 50 0]. 6 timesRepeat: [t check]. {Seen. t fingers}", "((#down 300 200) ((300 200 50)))"),
    ("t check. Bus report: #[0 0 0 0 1 10 20 0 50 0]. t check. Seen", "(#down 300 200 #up 300 200 #down 10 20)"),
    # The FT3168 says how many fingers there are. The upper half of the high bytes means something else.
    ("t := FT3168 on: Bus. Seen := #(). t whenDown: [:x :y | Seen := Seen , {#down. x. y}]; whenMoved: [:x :y | Seen := Seen , {#moved. x. y}]; whenUp: [:x :y | Seen := Seen , {#up. x. y}]. Bus report: #[0 1 2 3 4 5 6 7 8 9 10]. t check. {Seen. t fingers}", "(() ())"),
    ("Bus report: #[1 129 44 16 200 0 0 0 0 0 0]. t check. {Seen. t fingers}", "((#down 300 200) ((300 200)))"),
    ("Bus report: #[2 129 45 16 200 0 0 128 9 33 4]. t check. {Seen. t fingers}", "((#down 300 200 #moved 301 200) ((301 200) (9 260)))"),
    ("Bus report: #[255 255 255 255 255 255 255 255 255 255 255]. t check. Seen", "(#down 300 200 #moved 301 200 #up 301 200)"),
]

# What goes to the displays: columns, and for the SH8601 lines too, in groups, and only lines that are there
displays = [
    ("(SPD2010 on: (SPI sck: 10 data: #(11 12 13 14) selectPin: 9 frequency: 40000000 mode: 0) width: 16 height: 3)"
     " fillX: 5 y: 1 width: 1 height: 1 color: 16rFFFFFF; showX: 5 y: 1 width: 3 height: 5",
     ["02 00 2a 00 00 04 00 07", "02 00 2b 00 00 01 00 02", "32 00 2c 00", "8 bytes: 00 00 ff ff 00 00 00 00", "8 bytes: 00 00 00 00 00 00 00 00"]),
    ("(SH8601 on: (SPI sck: 10 data: #(11 12 13 14) selectPin: 9 frequency: 40000000 mode: 0) width: 16 height: 4)"
     " fillX: 5 y: 1 width: 1 height: 1 color: 16rFFFFFF; brightness: 100; showX: 5 y: 1 width: 2 height: 1",
     ["02 00 51 00 ff", "02 00 2a 00 00 04 00 07", "02 00 2b 00 00 00 00 01", "32 00 2c 00", "8 bytes: 00 00 00 00 00 00 00 00", "8 bytes: 00 00 ff ff 00 00 00 00"]),
]


def ask(lines, *options):
    text = "".join(line + "\nTranscript show: '----'; cr\n" for line in lines)
    run = subprocess.run([MST, "-m", "2048", *options, "build/canvas_test.img"], input=text, capture_output=True, text=True, timeout=100)
    return [g.strip("\n") for g in run.stdout.split("----\na TranscriptStream\n")], run


if __name__ == "__main__":
    failures = 0
    names = ["a", "c", "d", "e", "t", "p", "n"]
    got, run = ask([f"{n} := nil" for n in names] + ["[Bus isNil] whileTrue: [Smalltalk wait: 1]. nil"] + [line for line, _ in tests])
    got = got[len(names) + 1:]
    for (line, want), answer in zip(tests, got):
        if answer.endswith("\nnil"):
            answer = answer[:-4]
        if not ("Error" in answer and want[1:] in answer if want[0] == "!" else answer == want):
            failures += 1
            print(f"FAIL {line}\n     expected:\n{want}\n     got:\n{answer[:900]}")
    if len(got) != len(tests) + 1:
        failures += 1
        print("FAIL number of answers", len(got), run.stderr[-900:])

    for display, sent in displays:
        run = ask([display], "-v")[1]
        answer = run.stdout + run.stderr
        lines = [x.split(": ", 1)[1].rstrip("]") if "mode 0: " in x else x.split("lines, ")[1].rstrip("]") for x in answer.split("\n") if x.startswith("[spi")]
        if lines != sent:
            failures += 1
            print("FAIL what is sent to the display:", answer)

    # Any numbers at all: nothing outside of the pixels is touched, which the checks of the compiler tell.
    r = random.Random(5)

    def n():
        return r.choice([r.randint(-20, 60), round(r.uniform(-30, 70), 2), r.choice([0, -99999, 99999, 0.5, 40])])
    lines = ["c := Canvas width: 40 height: 30. nil"]
    for _ in range(1500):
        lines.append(r.choice([
            f"c lineFromX: {n()} y: {n()} toX: {n()} y: {n()} width: {n()} color: 255. 0",
            f"c arcX: {n()} y: {n()} radius: {n()} width: {n()} from: {n()} sweep: {n()} color: 65280. 0",
            f"c circleX: {n()} y: {n()} radius: {n()} width: {n()} color: 65280. 0",
            f"c fillX: {n()} y: {n()} width: {n()} height: {n()} color: 77777. 0",
            f"c roundArcX: {n()} y: {n()} radius: {n()} width: {n()} from: {n()} sweep: {n()} color: {{65280. 40}}. 0",
            f"c triangleX: {n()} y: {n()} x: {n()} y: {n()} x: {n()} y: {n()} color: {{255. 70}}. 0",
            f"c fillX: {n()} y: {n()} width: {n()} height: {n()} from: 255 to: 16rFF0000. 0",
            f"c jpeg: {RED} x: {n()} y: {n()}. 0" if r.random() < .1 else "0",
            f"c text: 'gW~ 1' x: {n()} y: {n()} font: Fonts medium color: 77777. 0",
            f"c draw: c x: {n()} y: {n()} left: {n()} top: {n()} width: {n()} height: {n()}. 0"]))
    got, run = ask(["c := nil"] + lines)
    # radius - width can be farther away than is allowed
    bad = [(line, a) for line, a in zip(lines[1:], got[2:]) if a != "0" and "too far away" not in a]
    if bad or len(got) != len(lines) + 2:
        failures += 1
        print("FAIL any numbers", len(got), bad[:3], run.stderr[-900:])
    print(f"canvas: {len(tests) + 1} checks and {len(lines) - 1} shapes, {failures} failures")
    sys.exit(failures != 0)
