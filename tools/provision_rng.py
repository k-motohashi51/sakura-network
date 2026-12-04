#!/usr/bin/env python3
"""Enroll a GR-SAKURA once using the Mac OS random generator. Never print the seed."""
import os
import re
import secrets
import select
import subprocess
import sys
import termios
import time
import tty

def board_port():
    tree = subprocess.check_output(["ioreg", "-r", "-n", "Gadget Renesas SAKURA", "-l", "-w", "0"], text=True)
    ports = re.findall(r'"IOCalloutDevice" = "(/dev/cu\.usbmodem[^"]+)"', tree)
    if len(ports) != 1:
        raise SystemExit("Connect one GR-SAKURA running the sketch and close the serial monitor.")
    return ports[0]

def send(fd, packet):
    end = time.monotonic() + 5
    while packet:
        if not select.select([], [fd], [], max(0, end-time.monotonic()))[1]:
            raise SystemExit("USB serial write timed out.")
        try:
            count = os.write(fd, packet)
        except BlockingIOError:
            continue
        if not count:
            raise SystemExit("USB serial disconnected.")
        packet = packet[count:]


def reply(fd):
    end = time.monotonic() + 10
    buf = bytearray()
    while time.monotonic() < end:
        if not select.select([fd], [], [], max(0, end-time.monotonic()))[0]:
            break
        chunk = os.read(fd, 256)
        if not chunk:
            break
        buf.extend(chunk)
        while b'\n' in buf:
            line, _, tail = buf.partition(b'\n')
            buf = bytearray(tail)
            if line.startswith(b'RNG '):
                return bytes(line).rstrip(b'\r')
    raise SystemExit("No RNG response from the board.")

def main():
    fd = os.open(board_port(), os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    original = termios.tcgetattr(fd)
    try:
        tty.setraw(fd)
        attrs = termios.tcgetattr(fd)
        attrs[4] = attrs[5] = termios.B115200
        termios.tcsetattr(fd, termios.TCSAFLUSH, attrs)
        send(fd, b'\rRNG?\r')
        status = reply(fd)
        if status == b'RNG unprovisioned':
            packet = b'RNG INIT ' + secrets.token_hex(32).encode('ascii') + b'\r'
            send(fd, packet)
            status = reply(fd)
        if not re.fullmatch(rb'RNG ready generation=[0-9]+', status):
            raise SystemExit("Seed provisioning unavailable. Check RNG? on the serial console.")
        print(status.decode('ascii'))
    finally:
        try:
            termios.tcsetattr(fd, termios.TCSANOW, original)
        finally:
            os.close(fd)

if __name__ == "__main__":
    main()
