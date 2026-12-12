#!/usr/bin/env python3
"""Extract Linux/Qt PNG icons verbatim from the production macOS ICNS asset."""
import argparse
from pathlib import Path
import struct

SIZES = {b"icp4": 16, b"icp5": 32, b"ic12": 64, b"ic07": 128,
         b"ic08": 256, b"ic09": 512, b"ic10": 1024}


def extract(source, destination):
    if source.stat().st_size > 8 * 1024 * 1024:
        raise ValueError("The application icon exceeds 8 MiB")
    data = source.read_bytes()
    if len(data) < 8 or data[:4] != b"icns" or struct.unpack(">I", data[4:8])[0] != len(data):
        raise ValueError("Invalid application ICNS header")
    icons, offset = {}, 8
    while offset < len(data):
        if len(data) - offset < 8:
            raise ValueError("Truncated ICNS entry")
        kind, length = struct.unpack(">4sI", data[offset:offset + 8])
        if length < 8 or length > len(data) - offset:
            raise ValueError("Invalid ICNS entry length")
        payload = data[offset + 8:offset + length]
        if kind in SIZES:
            size = SIZES[kind]
            if (len(payload) < 33 or payload[:8] != b"\x89PNG\r\n\x1a\n"
                    or payload[12:16] != b"IHDR"
                    or struct.unpack(">II", payload[16:24]) != (size, size)
                    or size in icons):
                raise ValueError("Invalid or duplicate application PNG size")
            icons[size] = payload
        offset += length
    if set(icons) != set(SIZES.values()):
        raise ValueError("The macOS icon is missing a required PNG representation")
    destination.mkdir(parents=True, exist_ok=True)
    for size, payload in icons.items():
        output = destination / f"{size}.png"
        if not output.exists() or output.read_bytes() != payload:
            output.write_bytes(payload)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    arguments = parser.parse_args()
    extract(arguments.source, arguments.destination)


if __name__ == "__main__":
    main()
