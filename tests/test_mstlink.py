#!/usr/bin/env python3
"""End to end: mstlink keeps a program running in build/mst up to date."""
import atexit
import os
import pathlib
import pty
import queue
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
failures = checks = 0


class Process:
    """Collects a program's output; it can be typed at."""

    def __init__(self, *command, cwd=None, tty=False):
        self.tty = tty
        if tty:
            master, slave = pty.openpty()
            self.process = subprocess.Popen(command, cwd=cwd, stdin=slave, stdout=slave, stderr=slave)
            os.close(slave)
            self.read_fd = self.write_fd = master
        else:
            self.process = subprocess.Popen(command, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            self.read_fd, self.write_fd = self.process.stdout.fileno(), self.process.stdin.fileno()
        atexit.register(self.process.kill)  # even if a test breaks off
        self.queue, self.text = queue.Queue(), ""
        threading.Thread(target=self.collect, daemon=True).start()

    def collect(self):
        try:
            while data := os.read(self.read_fd, 4096):
                self.queue.put(data.decode(errors="replace").replace("\r", ""))
        except OSError:
            pass
        self.queue.put(None)

    def type(self, text):
        os.write(self.write_fd, text.encode())

    def wait_for(self, want, seconds=15):
        """Read until the text appears; forget everything up to it."""
        global failures, checks
        checks += 1
        end = time.time() + seconds
        while want not in self.text:
            try:
                data = self.queue.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                data = None
            if data is None:
                failures += 1
                print(f"FAIL waiting for {want!r}\n     got: {self.text[-300:]!r}")
                return False
            self.text += data
        self.text = self.text[self.text.index(want) + len(want):]
        return True


def check(ok, what, got=""):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
        print(f"FAIL {what}\n     got: {got}")


def main():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = str(s.getsockname()[1])
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        code = folder / "code"
        code.mkdir()
        ticker = code / "Ticker.st"
        ticker.write_text("Object subclass: #Ticker\n    instanceVariableNames: 'n'!\n\n!Ticker methodsFor: 'x'!\nword\n    ^'one'!\n\nold\n    ^1!\n\n"
                          "run\n    [true] whileTrue: [Transcript show: self word; cr. Smalltalk wait: 20]! !\n")
        (code / "Main.st").write_text("Object subclass: #Main!\nSmalltalk at: #T put: nil!\n!Main class methodsFor: 'x'!\nstart\n    T := Ticker new.\n    T run! !\n")
        subprocess.run([ROOT / "build/mstc", "-b", ROOT / "build/base.img", "-o", folder / "app.img", ticker, code / "Main.st"], check=True, stdout=subprocess.DEVNULL)
        vm = Process(ROOT / "build/mst", "-l", port, folder / "app.img", tty=True)
        vm.wait_for("one")

        def link_once(*options):
            r = subprocess.run([ROOT / "build/mstlink", "-1", "-d", "localhost:" + port, *options, code], cwd=folder, capture_output=True, text=True, timeout=30)
            return r.returncode, r.stdout + r.stderr

        def edit(old, new):
            text = ticker.read_text()
            assert old in text, old
            ticker.write_text(text.replace(old, new))

        result = link_once()
        check(result == (0, "the board has the same code as the files\n"), "nothing to send", result)

        # Without a restart
        edit("'one'", "'two!!'")
        edit("old\n    ^1!\n\n", "")
        result = link_once()
        check(result[0] == 0 and "changed Ticker>>word" in result[1] and "removed Ticker>>old" in result[1] and "run" not in result[1], "only what changed", result)
        vm.wait_for("two!")

        # Mistakes: found here, with a line number, and not sent
        edit("'two!!'", "zork")
        result = link_once()
        check(result[0] == 1 and "Ticker.st: line 6, column 6: undeclared variable zork" in result[1], "mistakes are reported", result)
        edit("zork", "'three'")

        # Watching files
        link = Process(ROOT / "build/mstlink", "-d", "localhost:" + port, "code", cwd=folder)
        link.wait_for("changed Ticker>>word")
        vm.wait_for("three")
        edit("'n'", "'n more'")
        edit("^'three'", "more := (more isNil ifTrue: [0] ifFalse: [more]) + 1.\n    ^'four ', more printString")
        link.wait_for("changed class Ticker")
        link.wait_for("changed Ticker>>word")
        vm.wait_for("four 3")
        (code / "Extra.st").write_text("Ticker subclass: #Extra!\n!Extra class methodsFor: 'x'!\ninitialize\n    ^self! !\n!Extra methodsFor: 'x'!\nword\n    ^super word, '!!'! !\n")
        link.wait_for("added class Extra")
        link.wait_for("runs at the next boot")
        link.process.kill()

        # Edits at the board's prompt
        vm.process.send_signal(signal.SIGINT)
        vm.wait_for("st> ")
        vm.wait_for("four")  # the application goes on; the prompt works meanwhile
        vm.type("Ticker compile: 'word ^''five'''. Ticker compile: 'extra ^''\nsix!'' size'. Integer compile: 'half ^self // 2'\n")
        vm.wait_for("#half")
        result = link_once()
        check(result[0] == 1 and "1 method differs" in result[1], "edits on the board are not overwritten", result)
        vm.type("T word\n")
        vm.wait_for("'five'")
        result = link_once("-p")
        check(result[0] == 0, "pulling edits", result)
        text = ticker.read_text()
        check("\nword ^'five'!\n" in text and "!Ticker methodsFor: 'as yet unclassified'!\nextra ^'\nsix!!' size! !\n" in text and "more isNil" not in text, "edits are in the file", text)
        check((code / "IntegerExtensions.st").read_text() == "!Integer methodsFor: 'as yet unclassified'!\nhalf ^self // 2! !\n", "a file for the extension")
        result = link_once()
        check(result == (0, "the board has the same code as the files\n"), "in step again", result)
        vm.type("Ticker compile: 'more2 ^2'. Ticker new extra\n")
        vm.wait_for("5\n")
        link_once("-p")
        text = ticker.read_text()
        check("size!\n\nmore2 ^2! !\n" in text and text.count("unclassified") == 1, "pulled methods share a section", text)
        vm.type("Ticker compile: 'word ^''six'''\n")
        vm.wait_for("#word")
        result = link_once("-f")
        check(result[0] == 0, "discarding edits", result)
        vm.type("Processor terminateOthers. T word\n")
        vm.wait_for("'five'")
        time.sleep(0.2)
        vm.type("[T word. 'still ', 'here'] value\n")
        vm.wait_for("'still here'")
        check("five" not in vm.text, "the application has stopped", vm.text)

        # A VM that comes back gets everything again.
        link = Process(ROOT / "build/mstlink", "-d", "localhost:" + port, "code", cwd=folder)
        link.wait_for("same code")
        vm.process.kill()
        link.wait_for("lost the connection")
        vm = Process(ROOT / "build/mst", "-l", port, folder / "app.img", tty=True)
        vm.wait_for("one")
        link.wait_for("connected to")
        link.wait_for("changed Ticker>>word")
        vm.wait_for("five")
        link.process.kill()

        # Everything is in the changes file.
        changes = (folder / "changes.st").read_text()
        for want in ("!Ticker methodsFor: 'as yet unclassified'!\nword\n    ^'two!!'! !", "Ticker removeSelector: #old!", "word ^'six'! !", "typed on the board",
                     "Object subclass: #Ticker\n    instanceVariableNames: 'n more'!"):
            check(want in changes, f"in the changes file: {want!r}", changes)
        vm.process.kill()
    print(f"mstlink: {checks} checks, {failures} failures")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
