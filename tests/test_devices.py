#!/usr/bin/env python3
"""A project of two devices that share classes: tests/test_devices.py"""
import http.client
import json
import pathlib
import socket
import subprocess
import sys
import tempfile
import time

import test_mstlink as t
from test_mstlink import ROOT, Process, check


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return str(s.getsockname()[1])


def main():
    with tempfile.TemporaryDirectory() as name:
        top = pathlib.Path(name).resolve()

        def write(path, text):
            (top / path).parent.mkdir(parents=True, exist_ok=True)
            (top / path).write_text(text)

        main_class = "Object subclass: #Main!\nSmalltalk at: #P put: nil!\n!Main class methodsFor: 'x'!\nstart\n    P := Packet new! !\n"
        write("robots/bus/Packet.st", "Object subclass: #Packet!\n!Packet methodsFor: 'x'!\nname\n    ^'packet'! !\n")
        write("robots/range/Near.st", "Object subclass: #Near!\n")
        write("robots/range/Far.st", "Object subclass: #Far!\n")
        write("roz/head/device.txt", "name = Roz head\nboard = WeActF405\npath = ../../robots\nuses = bus range/Near.st\nid = 131\n")
        write("roz/head/Main.st", main_class)
        write("roz/head/Neck.st", "Object subclass: #Neck!\n")
        write("roz/power/device.txt", "name = Roz power\nboard = TinyS3\nuses = ../../robots/bus # and nothing else\nid = 132\nbutton =\n")
        write("roz/power/Main.st", main_class)
        write("roz/notes/readme.txt", "not a device")

        def run(*command, cwd=top):
            r = subprocess.run([str(c) for c in command], cwd=cwd, capture_output=True, text=True, timeout=20)
            return r.returncode, r.stdout + r.stderr

        # The builder
        for device in ("head", "power"):
            code, said = run(ROOT / "build/mstc", "-t", "-o", top / (device + ".tab"), "roz/" + device)
            check(code == 0 and f"name=Roz {device}\n" in said and "uses" not in said and "chip" not in said, device + ": its table", said)
            code, said = run(ROOT / "build/mstc", "-b", ROOT / "build/base.img", "-o", top / (device + ".img"), "roz/" + device)
            check(code == 0, device + ": its application", said)
        asked = subprocess.run([ROOT / "build/mst", "-t", top / "head.tab", top / "head.img"], input="[P isNil] whileTrue: [Smalltalk wait: 1]. {P name. Board at: #id. Board at: #led}\nNear new\nNeck new\nFar new\n", capture_output=True, text=True, timeout=10).stdout
        check(asked.startswith("('packet' 131 'B2')\na Near\na Neck\n") and "undeclared variable Far" in asked, "the head has just what it uses", asked)

        def broken(text, why, folder="roz/bad"):
            write(folder + "/device.txt", text)
            code, said = run(ROOT / "build/mstc", "-t", "-o", top / "x", folder)
            check(code != 0 and why in said, why, said)
            (top / folder / "device.txt").unlink()

        broken("board = WeActF405", "needs a name of its own")
        broken("name = x\nboard = Zork", "there is no board Zork")
        broken("name = x\nuses = zork", "there is no zork to use")
        broken("name = x\nname = y", "line 2: this name is there already")

        # mstlink
        port, web = free_port(), free_port()

        def vm(device, *options):
            return Process(ROOT / "build/mst", "-l", port, *(["-t", top / (device + ".tab")] if device else []), *options, tty=True)

        def link(*args):
            return run(ROOT / "build/mstlink", "-1", "-d", "localhost:" + port, *args)

        board = vm("head", top / "head.img")
        board.wait_for("; Roz head (Linux)")
        code, said = link("roz/head")
        check((code, said) == (0, "the board has the same code as the files\n"), "the right board", said)
        code, said = link("roz/power")
        check(code == 1 and "Roz power is not connected; localhost:" + port + " is Roz head (Linux)" in said, "the wrong board gets nothing", said)
        code, said = link("roz")
        check(code == 2 and "roz/head\n" in said and "roz/power\n" in said and "notes" not in said, "a project has to be used with -w", said)
        code, said = link("roz/head", "robots/range")
        check(code == 2 and "only argument" in said, "a device and something else", said)

        def ask(path, *strings):
            c = http.client.HTTPConnection("127.0.0.1", int(web), timeout=10)
            c.request("POST" if strings else "GET", path, "".join(s + "\0" for s in strings) if strings else None, {"Host": "localhost:" + web})
            r = c.getresponse()
            return r.status, r.read().decode(), r.headers

        board.process.kill()
        board = vm("power", top / "power.img")
        board.wait_for("Roz power (Linux)")
        project = Process(ROOT / "build/mstlink", "-d", "localhost:" + port, "-w", web, "roz", cwd=top)
        project.wait_for("connected to Roz power")
        project.wait_for("same code")

        def listing():
            c = json.loads(ask("/code")[1])
            return c, c["devices"][int(c["current"])]["name"], {k["name"] for k in c["classes"]}, {pathlib.Path(f["file"]).name: (f["part"], f["users"]) for f in c["files"]}

        c, device, classes, files = listing()
        check([(d["name"], d["chip"]) for d in c["devices"]] == [("Roz head", "STM32F405"), ("Roz power", "ESP32-S3")], "the devices", c["devices"])
        check(device == "Roz power" and classes == {"Main", "Packet"}, "it begins with the one that is connected", (device, classes))
        check(files == {"Main.st": ("", ""), "Packet.st": ("bus", "Roz head")}, "who uses what", files)
        packet = top / "robots/bus/Packet.st"
        said = ask("/method", "Packet", "i", "x", "name\n    ^'parcel'")[1]
        check("changed Packet>>name" in said and "cannot be built" not in said and "parcel" in packet.read_text(), "a shared class is changed where it is", said)
        said = ask("/method", "Main", "c", "x", "start\n    P := Packet new name")[1]
        check("cannot be built" not in said and "new name" not in (top / "roz/head/Main.st").read_text(), "Main is its own", said)
        # Something that only one of them has
        write("roz/power/Only.st", "Object subclass: #Only!\n")
        project.wait_for("added class Only")
        said = ask("/method", "Packet", "i", "x", "only ^Only new")[1]
        check("Roz head also uses this, and cannot be built any more" in said and "undeclared variable Only" in said, "it breaks the other", said)
        ask("/remove", "Packet", "i", "only")

        # The other one: another board is there, so nothing goes out
        head = next(d["folder"] for d in c["devices"] if d["name"] == "Roz head")
        check(ask("/device", "nonsense")[0] == 422, "no such device")
        check(ask("/device", head)[0] == 200, "choosing the head")
        project.wait_for("this is Roz head now")
        project.wait_for("Roz head is not connected; localhost:" + port + " is Roz power (Linux); waiting for it")
        c, device, classes, files = listing()
        check(device == "Roz head" and classes == {"Main", "Packet", "Neck", "Near"}, "its own code", (device, classes))
        check(files["Near.st"] == ("range", "") and files["Neck.st"] == ("", "") and "Far.st" not in files, "a single file of a folder", files)
        check([pathlib.Path(f["path"]).name for f in c["folders"]] == ["head", "bus"], "folders for new classes", c["folders"])
        check("is Roz power" in ask("/events?0")[2]["X-Trouble"], "the page is told why")
        said = ask("/method", "Neck", "i", "x", "turn ^1")[1]
        check("saved; it goes to the board when" in said, "changes without the board", said)
        bus = c["folders"][1]["path"]
        check(ask("/class", "Object subclass: #Shared", bus)[0] == 200 and (top / "robots/bus/Shared.st").exists(), "a new shared class")
        check(ask("/class", "Object subclass: #Mine", "/tmp")[0] == 200 and (top / "roz/head/Mine.st").exists(), "in no other folder")
        board.type("{Smalltalk at: #Main. Neck}\n")
        board.wait_for("undeclared variable Neck")
        board.process.kill()
        board = vm("", top / "head.img")
        project.wait_for("is a board without a table: Linux")
        board.process.kill()
        board = vm("head", top / "head.img")
        project.wait_for("connected to Roz head")
        project.wait_for("added Neck>>turn")
        # It is not this device any longer
        write("roz/head/device.txt", (top / "roz/head/device.txt").read_text().replace("Roz head", "Roz nose"))
        project.wait_for("this board is not Roz nose; nothing is sent")
        project.wait_for("Roz nose is not connected")
        write("roz/power/device.txt", "name = Roz nose")
        time.sleep(0.5)
        check(any("have the same name" in json.loads(ask("/code")[1])["error"] or ask("/device", d["folder"])[0] and "have the same name" in json.loads(ask("/code")[1])["error"] for d in c["devices"]), "two with one name")
        check(project.process.poll() is None, "still running")
        project.process.kill()
        board.process.kill()
    print(f"devices: {t.checks} checks, {t.failures} failures")
    return t.failures != 0


if __name__ == "__main__":
    sys.exit(main())
