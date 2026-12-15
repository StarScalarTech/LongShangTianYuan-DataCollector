"""Program the regen FNT2 assets over the board's 1 Mbaud debug UART."""

import argparse
from pathlib import Path
import struct
import zlib

import serial

MAGIC = b"FLS1"
INFO, READ, ERASE, WRITE, CRC = range(1, 6)
CHUNK = 8192
SECTOR = 4096
BLOCK = 65536
FONTS = (
    ("EN16.bin", 0x00010000, 20480, 0xFFE3B9B0),
    ("EN24.bin", 0x00020000, 35840, 0x66AEE23D),
    ("CN24.bin", 0x00610000, 6513440, 0x17FEACBB),
    ("CN32.bin", 0x01050000, 11506176, 0x2BEA6D60),
)


class FlashPort:
    def __init__(self, port):
        self.port = port

    def read_exact(self, count):
        data = self.port.read(count)
        if len(data) != count:
            raise RuntimeError(f"Serial reply incomplete ({len(data)}/{count})")
        return data

    def reply(self, operation, offset):
        magic, status, value = struct.unpack("<4sII", self.read_exact(12))
        if magic != MAGIC or status != 0:
            raise RuntimeError(f"Flash operation {operation}, offset 0x{offset:08X}, status {status}, magic {magic!r}")
        return value

    def request(self, operation, offset=0, size=0, checksum=0):
        self.port.write(struct.pack("<4sIIII", MAGIC, operation, offset, size, checksum))
        return self.reply(operation, offset)

    def read(self, offset, size):
        if self.request(READ, offset, size) != size:
            raise RuntimeError("Invalid length in flash read reply")
        return self.read_exact(size)

    def program(self, offset, data):
        if self.request(WRITE, offset, len(data), zlib.crc32(data)) != len(data):
            raise RuntimeError("Board did not accept the write length")
        self.port.write(data)
        self.reply(WRITE, offset)


def load_sources(dirs):
    assets = []
    for name, offset, size, checksum in FONTS:
        for directory in dirs:
            path = directory / name
            if not path.is_file():
                continue
            data = path.read_bytes()
            if data[:4] == b"FNT2" and len(data) == size and zlib.crc32(data) == checksum:
                assets.append((name, offset, data))
                break
        else:
            raise ValueError(f"Could not find {name} with the documented size and CRC32 0x{checksum:08X}")
    return assets


def crc_padding(size):
    fill = b"\xff" * BLOCK
    crc = 0
    while size:
        count = min(size, BLOCK)
        crc = zlib.crc32(fill[:count], crc)
        size -= count
    return crc


def verify(flash):
    for name, offset, size, expected in FONTS:
        actual = flash.request(CRC, offset, size)
        if actual != expected:
            raise RuntimeError(f"{name}: flash CRC32 0x{actual:08X}, expected 0x{expected:08X}")
        if flash.read(offset, 4) != b"FNT2":
            raise RuntimeError(f"{name}: incorrect flash signature")
        print(f"{name} @ 0x{offset:08X}: {size:,} bytes, CRC32 {actual:08X} verified", flush=True)


def upload(flash, assets, backup_dir):
    # Back up every occupied target region before erasing any target sector.
    pending = []
    for name, offset, source in assets:
        if flash.request(CRC, offset, len(source)) == zlib.crc32(source):
            print(f"{name}: flash CRC32 already matches", flush=True)
            continue
        size = (len(source) + SECTOR - 1) // SECTOR * SECTOR
        original_crc = flash.request(CRC, offset, size)
        if original_crc == crc_padding(size):
            pending.append((name, offset, source, 0))
            print(f"{name}: target sectors are blank", flush=True)
            continue

        original = bytearray()
        for pos in range(0, size, CHUNK):
            original.extend(flash.read(offset + pos, min(CHUNK, size - pos)))
        if zlib.crc32(original) != original_crc:
            raise RuntimeError(f"{name}: backup readback CRC32 mismatch")
        backup_dir.mkdir(parents=True, exist_ok=True)
        path = backup_dir / f"{offset:08x}-{name}.before"
        if path.is_file():
            if path.read_bytes() != original:
                raise RuntimeError(f"Existing backup differs from the board: {path}")
        else:
            with path.open("xb") as f:
                f.write(original)
        print(f"{name}: backed up {size:,} bytes to {path}", flush=True)
        pending.append((name, offset, source + original[len(source):], size))

    for name, offset, data, erase_size in pending:
        for pos in range(0, erase_size, BLOCK):
            flash.request(ERASE, offset + pos, min(BLOCK, erase_size - pos))
        for pos in range(0, len(data), CHUNK):
            flash.program(offset + pos, data[pos:pos + CHUNK])
            written = min(pos + CHUNK, len(data))
            if written % (1024 * 1024) == 0 or written == len(data):
                print(f"{name}: {written:,}/{len(data):,} bytes sent", flush=True)
    verify(flash)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("info", "upload", "verify"))
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--font-dir", action="append", type=Path, default=[])
    parser.add_argument("--backup-dir", type=Path, default=Path("font-backups"))
    args = parser.parse_args()
    assets = load_sources(args.font_dir) if args.mode == "upload" else []
    with serial.Serial(args.port, 1_000_000, timeout=60, write_timeout=3) as port:
        port.reset_input_buffer()
        flash = FlashPort(port)
        device = flash.request(INFO)
        print(f"{args.port}: JEDEC {device:06X}", flush=True)
        if device not in (0xEF4020, 0xEF7020):
            raise RuntimeError("Unexpected W25Q512 JEDEC ID")
        if args.mode == "upload":
            upload(flash, assets, args.backup_dir)
        elif args.mode == "verify":
            verify(flash)


if __name__ == "__main__":
    main()
