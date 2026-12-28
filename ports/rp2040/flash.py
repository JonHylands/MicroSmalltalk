#!/usr/bin/env python3
"""Write files to an RP2040's flash over USB, and start the firmware.

    flash.py ADDRESS FILE [ADDRESS FILE...]

A board that runs Micro Smalltalk is sent to its bootloader first. If there are
several, PORT=... in the environment, or for make, is part of the name of its port.
60-rp2040.rules lets you use the bootloader without being root."""
import ctypes
import fcntl
import glob
import os
import struct
import sys
import termios
import time

SAVED = 0x10180000  # see rp2040.ld
SECTOR = 4096
RULE = "sudo cp %s /etc/udev/rules.d/ && sudo udevadm control --reload" % os.path.join(
    os.path.dirname(os.path.abspath(__file__)), "60-rp2040.rules")


def serial_ports():
    return [p for p in glob.glob("/dev/serial/by-id/usb-MicroSmalltalk_RP2040_*") if os.environ.get("PORT", "") in p]


def wait_for(what, seconds):
    end = time.time() + seconds
    while not what():
        if time.time() > end:
            return False
        time.sleep(0.05)
    return True


def read(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return ""


def bootloader():
    """The folder in /sys of a chip in its bootloader, or None."""
    for path in glob.glob("/sys/bus/usb/devices/*/idVendor"):
        folder = os.path.dirname(path)
        if read(path) == "2e8a" and read(folder + "/idProduct") == "0003" and glob.glob(folder + "/*/bInterfaceClass"):
            return folder
    return None


class Bootloader:
    """Its interface for tools, PICOBOOT, is in section 2.8.5 of the RP2040's datasheet."""

    def __init__(self, folder):
        node = "/dev/bus/usb/%03d/%03d" % (int(read(folder + "/busnum")), int(read(folder + "/devnum")))
        if not wait_for(lambda: os.access(node, os.W_OK), 2):
            raise PermissionError("the bootloader is there, but you may not use it. Do this once, and unplug the board:\n" + RULE)
        self.file = os.open(node, os.O_RDWR)
        mine = [os.path.dirname(p) for p in glob.glob(folder + "/*/bInterfaceClass") if read(p) == "ff"][0]
        self.interface = int(read(mine + "/bInterfaceNumber"), 16)
        ends = [int(read(e), 16) for e in glob.glob(mine + "/ep_*/bEndpointAddress")]
        self.out, self.into = min(ends), max(ends)
        self.token = 0
        fcntl.ioctl(self.file, 0x8004550F, struct.pack("I", self.interface))  # USBDEVFS_CLAIMINTERFACE
        fcntl.ioctl(self.file, 0xC0185500, struct.pack("BBHHHIP", 0x41, 0x41, 0, self.interface, 0, 1000, 0))  # USBDEVFS_CONTROL: reset

    def transfer(self, end, data):
        """Send the bytes, or receive that many."""  # with a bytearray, ioctl answers how many it was
        size = data if isinstance(data, int) else len(data)
        buffer = ctypes.create_string_buffer(size) if isinstance(data, int) else ctypes.create_string_buffer(data, max(size, 1))
        n = fcntl.ioctl(self.file, 0xC0185502, bytearray(struct.pack("IIIP", end, size, 5000, ctypes.addressof(buffer))))  # USBDEVFS_BULK
        if n != size:
            raise OSError("the bootloader took %d bytes of %d" % (n, size))
        return buffer.raw[:size]

    def command(self, number, arguments, data=b""):
        size = data if isinstance(data, int) else len(data)
        self.token += 1
        self.transfer(self.out, struct.pack("<IIBBHI16s", 0x431FD10B, self.token, number, len(arguments), 0, size, arguments))
        if number & 0x80:
            answer = self.transfer(self.into, data)
            self.transfer(self.out, b"")
            return answer
        if size:
            self.transfer(self.out, data)
        self.transfer(self.into, 0)

    def write(self, address, data):
        self.command(0x01, b"\x01")  # EXCLUSIVE_ACCESS
        self.command(0x06, b"")  # EXIT_XIP
        for i in range(0, len(data), SECTOR):
            piece = data[i:i + SECTOR]
            where = struct.pack("<II", address + i, SECTOR)
            if self.command(0x84, where, SECTOR)[:len(piece)] == piece:
                continue  # as it is already
            piece += b"\xff" * (SECTOR - len(piece))
            self.command(0x03, where)  # FLASH_ERASE
            self.command(0x05, where, piece)  # WRITE
            if self.command(0x84, where, SECTOR) != piece:  # READ
                raise OSError("what is at %#x now is not what was written" % (address + i))

    def restart(self):
        self.command(0x02, struct.pack("<III", 0, 0, 100))  # REBOOT, in 100 ms
        os.close(self.file)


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
    files = [(int(a, 16), open(p, "rb").read(), p) for a, p in zip(sys.argv[1::2], sys.argv[2::2])]
    for address, data, path in files:
        if address + len(data) > SAVED:
            return f"{path} is too large: it would overwrite what programs have saved"
    if not bootloader():
        if not serial_ports():
            return "no board: hold BOOTSEL while you plug it in"
        if len(serial_ports()) > 1:
            return "there are several boards; choose one with PORT=, a part of its name:\n" + "\n".join(serial_ports())
        error = ask_for_bootloader(serial_ports()[0])
        if error:
            return error
        if not wait_for(bootloader, 10):
            return "the board did not start its bootloader: hold BOOTSEL while you plug it in"
    try:
        board = Bootloader(bootloader())
        for address, data, _ in files:
            print(f"writing {len(data)} bytes at {address:#x}", flush=True)
            board.write(address, data)
        board.restart()
    except OSError as e:
        return f"writing failed: {e.strerror or e}"
    if not wait_for(lambda: not bootloader() and serial_ports(), 10):
        return "written, but the board has not come back: unplug it and plug it in again"
    print("done")


if __name__ == "__main__":
    sys.exit(main())
