"""Interactive ML307C AT terminal over ST-LINK's virtual COM port."""

import argparse
import sys
import time

import serial


def request(port, command):
    packet = ("@" + command + "\n").encode("ascii")
    if len(packet) > 385 or not command.isascii() or not command.isprintable():
        raise ValueError("Expected 1-383 printable ASCII characters")
    # Leave room for polling latency in the VCP RX FIFO.
    for offset in range(0, len(packet), 12):
        if offset:
            time.sleep(0.002)
        port.write(packet[offset:offset + 12])
    header = port.readline()
    parts = header.split()
    if len(parts) != 3 or parts[0] != b"ML1":
        raise RuntimeError(f"No valid response from the debug console: {header!r}")
    status = parts[1].decode("ascii")
    size = int(parts[2])
    if not 0 <= size <= 2048:
        raise RuntimeError("Invalid response length")
    body = port.read(size)
    if len(body) != size:
        raise RuntimeError(f"Incomplete reply: {len(body)}/{size} bytes")
    return status, body


def show(port, command):
    status, body = request(port, command)
    if body:
        print(body.decode("utf-8", errors="backslashreplace").replace("\r\n", "\n").rstrip())
    if status != "OK":
        print(f"[{status}]")
    return status


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--uart", type=int, choices=(4, 5), default=5)
    parser.add_argument("--baud", type=int, default=115200, help="MCU-to-module baud rate")
    parser.add_argument("--command", action="append", help="Run an AT command and exit; repeat to query several")
    args = parser.parse_args()
    with serial.Serial(args.port, 1_000_000, timeout=5, write_timeout=3) as port:
        port.reset_input_buffer()
        for setup in (f"port {args.uart}", f"baud {args.baud}"):
            status, body = request(port, setup)
            if status != "OK":
                raise RuntimeError(body.decode("ascii", errors="replace"))
        if args.command:
            passed = True
            for command in args.command:
                print(f"> {command}")
                passed &= show(port, "at " + command) == "OK"
            return 0 if passed else 1
        print("Enter AT commands. Local commands: :status, :port 4, :port 5, :baud 9600, :read, :quit")
        while True:
            try:
                command = input("ML307C> ").strip()
                if not command:
                    continue
                if command == ":quit":
                    return 0
                show(port, command[1:] if command.startswith(":") else "at " + command)
            except (KeyboardInterrupt, EOFError):
                print()
                return 0
            except (RuntimeError, UnicodeError, ValueError) as error:
                print(error, file=sys.stderr)


if __name__ == "__main__":
    raise SystemExit(main())
