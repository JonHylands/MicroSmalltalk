#!/usr/bin/env python3
"""End to end: mstlink keeps a program running in build/mst up to date."""
import atexit
import http.client
import json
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


def test_files(folder, port):
    """The options for files in the flash of the board, whose program goes on"""
    here = folder / "files"
    (here / "sub").mkdir(parents=True)

    def link(*options, cwd=here):
        r = subprocess.run([ROOT / "build/mstlink", "-d", "localhost:" + port, *options], cwd=cwd, capture_output=True, text=True, timeout=30)
        return r.returncode, r.stdout + r.stderr

    big = bytes(i * i // 7 % 256 for i in range(40000))
    (here / "big.bin").write_bytes(big)
    (here / "empty").write_bytes(b"")
    (here / "config.json").write_text('{"speed": 40}\n')
    (here / "bad.json").write_text('{"speed": 40\n "id": 3}\n')
    (here / "notes").write_text("no json, so {")
    check(link("--files") == (0, "there are no files\n"), "no files", link("--files"))
    result = link("--put", "config.json", "--put", "big.bin", "--put", "empty", "--put", "notes", "--files")
    check(result == (0, "put config.json, 14 bytes\nput big.bin, 40000 bytes\nput empty, 0 bytes\nput notes, 13 bytes\n"
                        "     14  config.json\n  40000  big.bin\n      0  empty\n     13  notes\n"), "files to the board", result)
    result = link("--put", "../config.json", cwd=here / "sub")
    check(result == (0, "the board has the same config.json\n"), "the same again", result)
    result = link("--put", "bad.json", "--put", "config.json")
    check(result == (1, "bad.json is not proper JSON: line 2, column 2: expected , or }\n"), "a mistake is not sent, nor what follows", result)
    result = link("--get", "big.bin", "--get", "empty", "--get", "config.json", cwd=here / "sub")
    check(result[0] == 0 and (here / "sub/big.bin").read_bytes() == big and (here / "sub/empty").read_bytes() == b"", "files from the board", result)
    (here / "config.json").write_text("mine")
    result = link("--get", "config.json")
    check(result[0] == 1 and "differs" in result[1] and (here / "config.json").read_text() == "mine", "another file is not replaced", result)
    result = link("-f", "--get", "config.json")
    check(result[0] == 0 and (here / "config.json").read_text() == '{"speed": 40}\n', "unless it should be", result)
    check(link("--get", "zork") == (1, "there is no file zork\n"), "no such file")
    (here / ("n" * 70)).write_text("x")
    result = link("--put", "n" * 70)
    check(result[0] == 1 and "1 to 63" in result[1], "a long name", result)
    (here / "huge").write_bytes(bytes(70000))
    result = link("--put", "huge")
    check(result[0] == 1 and "65535" in result[1], "too large", result)
    result = link("--remove", "big.bin", "--remove", "empty", "--remove", "notes", "--files")
    check(result[0] == 0 and result[1].endswith("     14  config.json\n") and result[1].count("bin") == 1, "removing", result)
    check(link("--files", "../code/Ticker.st")[0] == 2 and link("--files", "-1")[0] == 2, "options that do not go together")


def test_web(folder, code, ticker, port):
    """The requests of the web page; tests/test_page.mjs uses the page itself."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        web = str(s.getsockname()[1])
    link = Process(ROOT / "build/mstlink", "-d", "localhost:" + port, "-w", web, "code", cwd=folder)
    link.wait_for("same code")
    here = "localhost:" + web

    def ask(path, *strings, **headers):
        c = http.client.HTTPConnection("127.0.0.1", int(web), timeout=10)
        c.request("POST" if strings else "GET", path, "".join(s + "\0" for s in strings) if strings else None, {"Host": here, **headers})
        r = c.getresponse()
        return r.status, r.read().decode()

    check(ask("/")[0] == 200, "the page")
    base = json.loads(ask("/code")[1])["baseMethods"]
    without = [m["cls"] + ">>" + m["selector"] for m in base if not m["source"]]
    check(not without, "methods written in C are described in tools/primitives.st", without)
    described = (ROOT / "tools/primitives.st").read_text().split("\n\n!", 1)[1].count("!\n\n") + 1
    shown = [m for m in base if m["source"].endswith("<primitive>")]
    check(len(shown) == described, "each description belongs to a method", (len(shown), described))
    check(ask("/", Host="evil.example:" + web)[0] == 403, "another host name is refused")
    check(ask("/link/P", "0", Origin="http://evil.example")[0] == 403, "another site is refused")
    check(ask("/link/P", "0", Origin="http://" + here)[0] == 200, "our own page is not")
    check(ask("/nothing")[0] == 404, "no such page")
    check(ask("/link/M", "Ticker", "i", "1", "word ^1")[0] == 422, "code only goes through the files")
    idle = [socket.create_connection(("127.0.0.1", int(web))) for _ in range(30)]
    check(ask("/events?0")[0] == 200, "idle connections do no harm")
    for s in idle:
        s.close()
    listing = json.loads(ask("/code")[1])
    check(any(m["cls"] == "Array" and m["category"] != "as yet unclassified" for m in listing["baseMethods"]), "base classes have categories")

    # A file with odd spacing and comments, which must survive
    odd = code / "Odd.st"
    first = '"A comment!!"!\nObject subclass: #Odd!\n\n!Odd methodsFor: \'a\'!\none\n    ^1!\n\ntwo\n    ^2! !\n"between"!\n!Odd methodsFor: \'b\'!three ^3!!!   !\n'
    first = first.replace("^3!!!", "^\'3!!\'!")
    odd.write_text(first)
    link.wait_for("added Odd>>three")

    def file_is(want, what):
        check(odd.read_text() == want, what, odd.read_text())

    check(ask("/method", "Odd", "i", "a", "two\n    ^zork") == (422, "line 2, column 6: undeclared variable zork"), "a mistake", )
    check(ask("/method", "Odd", "i", "it's", "two ^2")[0] == 422, "a bad category")
    file_is(first, "nothing has changed")
    status, answer = ask("/method", "Odd", "i", "a", "  two\n    ^'2!'\n")
    check(status == 200 and answer.startswith("two\0changed Odd>>two"), "changing a method", answer)
    second = first.replace("^2", "^'2!!'")
    file_is(second, "only the method has changed")
    ask("/method", "Odd", "i", "b", "two ^2")
    file_is(second.replace("!\n\ntwo\n    ^'2!!'! !", "! !").replace("three ^'3!!'!   !", "three ^'3!!'!\n\ntwo ^2!   !"), "moving to another category")
    ask("/remove", "Odd", "i", "three")
    ask("/remove", "Odd", "i", "one")
    file_is('"A comment!!"!\nObject subclass: #Odd!\n\n"between"!\n!Odd methodsFor: \'b\'!two ^2!   !\n', "removing methods and an empty section")
    ask("/class", "\"In front\" Object subclass: #Odd instanceVariableNames: 'x'")
    check(odd.read_text().startswith("\"In front\"!\n\nObject subclass: #Odd instanceVariableNames: 'x'!\n\n"), "a comment in front", odd.read_text())
    ask("/class", "Object subclass: #Odd instanceVariableNames: 'x'.\n\n\"A better comment!\"")
    check(odd.read_text().startswith("\"A better comment!!\"!\n\nObject subclass: #Odd instanceVariableNames: 'x'!\n\n"), "changing a class and its comment", odd.read_text())
    shown = json.loads(ask("/code")[1])
    check([c["comment"] for c in shown["classes"] if c["name"] == "Odd"] == ["A better comment!"], "the comment of a class")
    comments = {c["name"]: c["comment"] for c in shown["baseClasses"]}
    check("selectPin" in comments["SPI"] and comments["Semaphore"].startswith("Lets processes"), "comments of base classes")
    for bad in ("Object subclass: #Odd!", '"Only a comment"', 'Object subclass: #Odd "not closed', 'Object subclass: #Odd "one" "two" 3', "3 + 4", "", "Nope subclass: #Odd", "Object subclass: #String"):
        check(ask("/class", bad)[0] == 422, "bad definition: " + bad)
    check(ask("/remove", "Odd", "i", "nope")[0] == 422, "removing what is not there")
    check(ask("/method", "String", "i", "extra", "twice ^self, self")[0] == 200 and "twice" in (code / "StringExtensions.st").read_text(), "extending a base class")
    status, answer = ask("/link/E", "1", "", "0", "'ab' twice")
    for _ in range(100):
        answer = ask("/link/V", "1")[1]
        if not answer.startswith("running"):
            break
        time.sleep(0.02)
    check(answer.startswith("done\0") and "'abab'" in answer, "evaluating", answer)
    link.process.kill()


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
        link.wait_for("removed Ticker>>old")  # the last of the changes
        vm.wait_for("five")
        link.process.kill()

        test_web(folder, code, ticker, port)
        test_files(folder, port)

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
