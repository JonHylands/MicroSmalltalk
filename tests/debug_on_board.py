#!/usr/bin/env python3
"""Use the debugger's requests (see src/link.h) on a board, by way of its
serial line. Needs pyserial, and a board without an application.

    tests/debug_on_board.py [port]
"""
import struct
import sys
import time

from run_on_board import Board


class Debugger(Board):
    seq = 0

    def request(self, op, *strings, limit=5):
        """The strings of the answer; an error raises RuntimeError."""
        data = b"".join(str(s).encode() + b"\0" for s in strings)
        self.seq = (self.seq + 1) & 255
        body = bytes([self.seq, ord(op)]) + struct.pack("<I", len(data)) + data
        self.port.write(b"\x01mst" + body + struct.pack("<I", checksum(body)))
        got, end = b"", time.time() + limit
        while time.time() < end:
            got += self.port.read(max(1, self.port.in_waiting))
            at = got.find(b"\x01mst")
            if at < 0 or len(got) < at + 14:
                continue
            size = struct.unpack("<I", got[at + 6:at + 10])[0]
            if len(got) < at + 14 + size:
                continue
            body = got[at + 4:at + 10 + size]
            assert struct.unpack("<I", got[at + 10 + size:at + 14 + size])[0] == checksum(body), "damaged answer"
            assert body[0] == self.seq, "answer to another request"
            answer = body[6:].decode()
            if body[1] == ord("e"):
                raise RuntimeError(answer)
            return answer.split("\0")[:-1]
        raise TimeoutError(repr(got[-300:]))

    def processes(self, seconds=30):
        f = self.request("P", seconds)
        return {f[i + 1]: dict(zip(("handle", "name", "priority", "state", "stops", "error"), f[i:i + 6])) for i in range(0, len(f), 6)}

    def act(self, name, action, frame=0):
        """Returns the process when it has stopped again, or None if it is gone."""
        p = self.processes()[name]
        self.request("A", p["handle"], p["stops"], action, frame)
        for _ in range(50):
            q = self.processes().get(name)
            if not q or (q["state"] in ("halted", "suspended", "failed") and q["stops"] != p["stops"]):
                return q
            time.sleep(0.01)
        return q

    def frame(self, name, frame):
        f = self.request("F", self.processes()[name]["handle"], frame)
        return (f[0][int(f[1]):int(f[2])] if f[1] else "?"), dict(zip(f[3::3], f[5::3]))

    def stack(self, name):
        f = self.request("S", self.processes()[name]["handle"])
        return [f"{f[i + 2]}>>{f[i + 3]}" for i in range(1, len(f), 4)]

    def evaluate(self, code, name=None, frame=0):
        number = int(time.time() * 1000) & 0xFFFFFFF
        self.request("E", number, self.processes()[name]["handle"] if name else "", frame, code)
        for _ in range(100):
            r = self.request("V", number)
            if r[0] != "running":
                return r[-1]
            time.sleep(0.01)
        raise TimeoutError(code)


def checksum(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


failures = 0
def check(got, want):
    global failures
    if got != want:
        failures += 1
        print(f"FAIL line {sys._getframe(1).f_lineno}: {got!r}, expected {want!r}")


def main():
    b = Debugger(*sys.argv[1:2])
    b.reset()
    for line in ("log := ''. n := 0", "Object subclass: #Calc instanceVariableNames: 'total'",
                 "Calc compile: 'bad: k | x | x := k + 1. x zork. ^x'",
                 "Calc compile: 'safe: k [self bad: k] ensure: [log := log , ''c'']. ^k'",
                 "[[true] whileTrue: [n := n + 1. Smalltalk wait: 1]] fork"):
        assert "Error" not in b.ask(line), line
    b.processes()
    b.ask("p := [log := log , (Calc new safe: 3) printString] newProcess. p name: 'job'; resume")
    for _ in range(50):  # it may not have had its turn yet
        p = b.processes()["job"]
        if p["state"] == "halted":
            break
        time.sleep(0.01)
    check((p["state"], p["error"]), ("halted", "SmallInteger doesNotUnderstand: #zork"))
    check(b.stack("job"), ["Calc>>bad:", "Calc>>safe:", "BlockClosure>>ensure:", "Calc>>safe:", ">>"])
    check(b.frame("job", 4), ("x zork", {"self": "a Calc", "k": "3", "x": "4"}))
    check(b.evaluate("x := x * 10. x + k", "job", 4), "43")
    check(b.frame("job", 4)[1]["x"], "40")
    check(b.ask("log"), "''")
    n = int(b.ask("n"))
    time.sleep(0.1)
    check(int(b.ask("n")) > n + 50, True)  # the others run on
    b.request("M", "Calc", "i", 1, "bad: k | x | x := k + 1. ^x")
    check(b.act("job", "b", 4)["state"], "halted")
    check(b.frame("job", 4)[0], "x := k + 1")
    t = time.time()
    check(b.act("job", "v", 4)["state"], "halted")
    print(f"a step takes {(time.time() - t) * 1000:.0f} ms, with 3 or more requests")
    check(b.frame("job", 4), ("^x", {"self": "a Calc", "k": "3", "x": "4"}))
    check(b.act("job", "r"), None)
    check(b.ask("log"), "'3'")
    b.ask("p := [3 halt. n := -1000. log := 'end'] newProcess. p name: 'job'; resume")
    check(b.frame("job", 0)[0], "3 halt")
    b.act("job", "v")
    check(b.frame("job", 0)[0], "n := -1000")
    times = []
    for _ in range(50):
        t = time.time()
        b.request("P", 30)
        times.append(time.time() - t)
    print(f"a request takes {sorted(times)[25] * 1000:.1f} ms")
    b.processes(1)  # as if the PC went away: it goes on after a second
    time.sleep(1.3)
    check(b.ask("log"), "'end'")
    check("Error" in b.ask("3 halt"), True)
    b.ask("Processor terminateOthers")
    print(f"debugger on the board: {failures} failures")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
