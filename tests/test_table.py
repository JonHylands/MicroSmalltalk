#!/usr/bin/env python3
"""Test the tables of boards, from text files to pins: tests/test_table.py"""
import glob
import os
import subprocess
import sys
import tempfile

failures = checks = 0


def check(ok, what, got=""):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
        print(f"FAIL {what}\n     got: {got}")


def table(out, *texts):
    """Make one from these; what mstc says, and whether it was content"""
    names = []
    for i, text in enumerate(texts):
        names.append(f"{folder}/t{i}.txt")
        with open(names[-1], "w") as f:
            f.write(text)
    run = subprocess.run(["build/mstc", "-t", "-o", out, *names], capture_output=True, text=True, timeout=10)
    return run.returncode == 0, run.stdout + run.stderr.replace(folder + "/", "")


def run(path, *lines, bundle=()):
    out = subprocess.run(["build/mst", "-v", "-t", path, *bundle], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=10)
    return out.stdout, out.stderr


with tempfile.TemporaryDirectory() as folder:
    t = folder + "/t.bin"
    ok, said = table(t, "# x\nname = My Board  # really\r\n\nled=B2\nid = 21\nratio = -0.5\nA0 = 5\nx9=\tC#4 \nlast = 7")
    check(ok and said == "name=My Board\nled=B2\nid=21\nratio=-0.5\nA0=5\nx9=C#4\nlast=7\n", "a table", said)
    out, log = run(t, "{Board name. Board at: #id. Board at: #ratio. Board at: 'x9'. Board at: #none ifAbsent: [3]}", "{Board includes: #id. Board includes: #i. Board includes: #idd}",
                   "Pin output: #led", "Pin output: #last", "Pin output: #A0", "Pin output: #x9", "Pin output: #ratio", "Pin output: #zork", "Board at: #zork", "Smalltalk boardValueOf: 3",
                   "I2C scl: #led sda: #last; scan")
    want = ["('My Board' 21 -0.5 'C#4' 3)", "(true false false)", "a Pin", "a Pin", "a Pin"]
    check(out.splitlines()[:5] == want, "its values", out)
    check(out.count("there is no pin of that name") == 3 and "the table of this board has no zork" in out and "expected a name" in out, "its errors", out)
    check("[pin 18 mode 3]" in log and "[pin 7 mode 3]" in log and "[pin 0 mode 3]" in log and "[pin 5 mode" not in log, "pins; A0 is the chip's", log)
    # More files
    ok, said = table(t, "name = A\nbutton = 1\nled = 3", "button =\nled = 4\nfoot = 5", "foot = 6")
    check(ok and said == "name=A\nled=4\nfoot=6\n", "later files win", said)
    for text, why in [("a = 1\na = 2", "line 2: this name is there already"), ("zork", "line 1: expected name = value"), ("\n9a = 1", "line 2: a name is"), ("a b = 1", "a name is"),
                      (" = 1", "a name is"), ("n" * 32 + " = 1", "a name is"), ("a = " + "x" * 4090, "too long")]:
        ok, said = table(t + "x", text)
        check(not ok and why in said, why, said)
    check(table(t + "x", "b = 0", "a = 1\nb = 1\nb = 2")[1].startswith("t1.txt: line 3: this name"), "twice in the second file")
    # Damaged
    with open(t, "rb") as f:
        good = f.read()
    for bad in (good[:-1] if len(good) % 4 else good[:-4], good[:14] + b"!" + good[15:], b"", b"\xff" * 64, b"MSBT\xff\xff\xff\xff" + good[8:]):
        with open(t, "wb") as f:
            f.write(bad)
        p = subprocess.run(["build/mst", "-t", t], input="3\n", capture_output=True, text=True, timeout=10)
        check(p.returncode != 0 and p.stdout == "", "damaged is refused", p.stdout + p.stderr)
    # The same image on every board
    out = subprocess.run(["build/mst"], input="{Board name. Board includes: #led}\nLed new\nSmalltalk boardTable\n", capture_output=True, text=True, timeout=10).stdout
    check("('a board without a table' false)" in out and "has no led or neopixel" in out, "without a table", out)
    for path in sorted(glob.glob("boards/*.txt")):
        ok, said = table(t, open(path).read())
        check(ok, path, said)
        if "led=" not in said and "neopixel=" not in said:
            out, log = run(t, "Led new")
            check("has no led or neopixel" in out, f"{path}: it has no LED", out + log)
            continue
        out, log = run(t, "l := Led new. l on. a := l isOn. l toggle. {a. l isOn}")
        check(out == "(true false)\n" and ("= 1]" in log or "grb 000014" in log), f"{path}: its LED", out + log)
    with open(folder + "/device.txt", "w") as f:
        f.write("name = Pump\nboard = WeActF405\nbutton =    # C13 is something else here\n")
    run_ = subprocess.run(["build/mstc", "-t", "-o", t, folder], capture_output=True, text=True, timeout=10)
    ok, said = run_.returncode == 0, run_.stdout + run_.stderr
    check(ok and "button=" not in said and "name=Pump" in said and "led=B2" in said, "a device without the button of its board", said)
print(f"table: {checks} checks, {failures} failures")
sys.exit(failures != 0)
