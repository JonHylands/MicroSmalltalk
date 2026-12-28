#!/usr/bin/env python3
"""Write files to an STM32F405's flash over USB, and start the firmware.

    flash.py ADDRESS FILE [ADDRESS FILE...]

A board that runs Micro Smalltalk is sent to its bootloader first. If there are
several, PORT=... in the environment, or for make, is part of the name of its port."""
import fcntl
import glob
import os
import subprocess
import sys
import tempfile
import termios
import time

FIRMWARE = "0x08000000"
SAVED = 0x080C0000  # see board.h


def in_bootloader():
    for path in glob.glob("/sys/bus/usb/devices/*/idVendor"):
        try:
            if open(path).read().strip() == "0483" and open(path.replace("Vendor", "Product")).read().strip() == "df11":
                return True
        except OSError:
            pass
    return False


def serial_ports():
    return [p for p in glob.glob("/dev/serial/by-id/usb-MicroSmalltalk_*") if os.environ.get("PORT", "") in p]


def wait_for(what, seconds):
    end = time.time() + seconds
    while not what():
        if time.time() > end:
            return False
        time.sleep(0.05)
    return True


def dfu(*args):
    p = subprocess.run(["dfu-util", "-d", "0483:df11", "-a", "0", *args], capture_output=True, text=True)
    return p.returncode == 0, p.stdout + p.stderr


def ask_for_bootloader(port):
    try:
        fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    except OSError as e:
        return f"{e.strerror}: is mstlink or a terminal connected to the board?"
    try:
        t = termios.tcgetattr(fd)
        t[4] = t[5] = termios.B1200
        termios.tcsetattr(fd, termios.TCSANOW, t)
        os.close(fd)
    except (OSError, termios.error):
        pass  # it is gone already
    return None


def main():
    files = list(zip(sys.argv[1::2], sys.argv[2::2]))
    for address, path in files:
        if int(address, 16) + os.path.getsize(path) > SAVED:
            return f"{path} is too large: it would overwrite what programs have saved"
    if not in_bootloader() and len(serial_ports()) > 1:
        return "there are several boards; choose one with PORT=, a part of its name:\n" + "\n".join(serial_ports())
    # Now and then a Feather restarts into its firmware instead. Then ask again.
    for _ in range(10):
        if in_bootloader() or not serial_ports():
            break
        error = ask_for_bootloader(serial_ports()[0])
        if error:
            return error
        wait_for(lambda: in_bootloader() or not serial_ports(), 1)
        wait_for(lambda: in_bootloader() or serial_ports(), 3)
    if not wait_for(in_bootloader, 5):
        return "no board in its bootloader: hold BOOT0 while you press RESET"
    if not wait_for(lambda: dfu("-l")[1].count("Found DFU"), 5):
        return "dfu-util may not use the board. If you have just installed it, unplug the board and start its bootloader again"
    for address, path in files:
        print(f"writing {os.path.getsize(path)} bytes at {address}", flush=True)
        ok, output = dfu("-s", address, "-D", path)
        if not ok or "File downloaded successfully" not in output:
            return output
    # Leaving means jumping to the address that was used last.
    with tempfile.TemporaryDirectory() as d:
        dfu("-s", FIRMWARE + ":4:leave", "-U", d + "/x")
    if not wait_for(lambda: not in_bootloader() and serial_ports(), 5):
        return "written, but the board has not come back: press RESET"
    print("done")


if __name__ == "__main__":
    sys.exit(main())
