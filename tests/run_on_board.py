#!/usr/bin/env python3
"""Run the test snippets on a board, through its prompt. Needs pyserial, and
a board without an application, since the tests define classes of their own.

    tests/run_on_board.py [port]
"""
import glob
import subprocess
import sys
import termios
import time

import serial


class Board:
    def __init__(self, port=None):
        port = port or (glob.glob("/dev/serial/by-id/usb-MicroSmalltalk_*") + glob.glob("/dev/serial/by-id/usb-Espressif_USB_JTAG*"))[0]
        self.path, self.takes_break = port, "MicroSmalltalk" in port
        self.open()
        self.port.write(b"\x03")
        self.read(3)

    def open(self):
        self.port = serial.Serial(self.path, 115200, timeout=0.05, write_timeout=2)

    def reset(self):
        if self.takes_break:  # that restarts it, and the port goes away for a moment
            try:
                self.port.send_break(0.1)
            except termios.error:  # it is gone already
                pass
            self.port.close()
            time.sleep(0.5)
            for _ in range(50):
                try:
                    self.open()
                    break
                except (OSError, serial.SerialException):
                    time.sleep(0.1)
            self.port.write(b"\x03")
            self.read()
            return
        self.port.dtr = False
        self.port.rts = True
        time.sleep(0.1)
        self.port.rts = False
        self.read()

    def read(self, limit=15):
        """Everything up to the next prompt."""
        data, end = b"", time.time() + limit
        while not data.endswith((b"\nst> ", b"\n... ")):
            data += self.port.read(max(1, self.port.in_waiting))
            if time.time() > end:
                raise TimeoutError(repr(data[-300:]))
        return data.decode(errors="replace").replace("\r\n", "\n")

    def ask(self, line, limit=15):
        """The output for one line, without its echo and the next prompt."""
        self.port.write(line.encode() + b"\r")
        text = self.read(limit)
        if text.endswith("... "):  # unfinished: an empty line gives up
            self.port.write(b"\r")
            text = self.read(limit)
            if text.endswith("... "):  # inside a string only Ctrl-C does
                self.port.write(b"\x03")
                self.read(limit)
                return "Error: string or comment has no closing quote"
        return text[text.index("\n") + 1:-4].rstrip("\n")


def main():
    board = Board(*sys.argv[1:2])
    items = subprocess.run(["build/test_vm", "list"], capture_output=True, check=True).stdout.decode().split("\0")[:-1]
    failures = count = 0
    board.reset()
    for source, want in zip(items[::2], items[1::2]):
        if source == "RESET":
            board.reset()
            continue
        if source == "$":  # at the prompt a newline follows, which is a character
            continue
        count += 1
        got = board.ask(source)
        if want.startswith("!"):
            ok = got.startswith("Error: ") and want[1:] in got
        elif want.startswith("?"):  # after error reports of processes
            ok = "Error in process" in got and got.endswith("\n" + want[1:])
        else:
            ok = got == want
        if not ok:
            failures += 1
            print(f"FAIL {source}\n     expected: {want}\n     got: {got}")
    print(f"on the board: {count} snippets, {failures} failures")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
