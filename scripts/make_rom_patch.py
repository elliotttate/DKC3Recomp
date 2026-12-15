#!/usr/bin/env python3
"""Create a checksum-verified BPS1 patch or an IPS patch between two 4 MiB SNES ROMs.

Use this after building a local Project: Pacifica ROM against your own clean
DKC3 USA v1.0 ROM so you can import the resulting .bps/.ips patch in the
DKC3Recomp launcher (Mods -> ROM PATCH, disabled by default).
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import sys
import zlib


EXPECTED_SIZE = 0x400000


def strip_smc_header(data: bytes) -> bytes:
    if len(data) == EXPECTED_SIZE + 512:
        return data[512:]
    return data


def bps_encode_number(value: int) -> bytes:
    if value < 0:
        raise ValueError("BPS varint must be non-negative")
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value == 0:
            out.append(byte | 0x80)
            return bytes(out)
        out.append(byte)
        value -= 1


def encode_bps(source: bytes, target: bytes) -> bytes:
    """Encode a valid, checksum-verified BPS1 patch (SourceRead / TargetRead)."""
    if len(source) != len(target):
        raise ValueError("BPS encoder expects equal-size 4 MiB ROM images")
    size = len(source)
    out = bytearray(b"BPS1")
    out.extend(bps_encode_number(size))
    out.extend(bps_encode_number(size))
    out.extend(bps_encode_number(0))  # metadata size

    pos = 0
    while pos < size:
        if source[pos] == target[pos]:
            start = pos
            while pos < size and source[pos] == target[pos]:
                pos += 1
            length = pos - start
            out.extend(bps_encode_number(((length - 1) << 2) | 0))
        else:
            start = pos
            while pos < size and source[pos] != target[pos]:
                pos += 1
            length = pos - start
            out.extend(bps_encode_number(((length - 1) << 2) | 1))
            out.extend(target[start:pos])

    src_crc = zlib.crc32(source) & 0xFFFFFFFF
    dst_crc = zlib.crc32(target) & 0xFFFFFFFF
    out.extend(struct.pack("<II", src_crc, dst_crc))
    patch_crc = zlib.crc32(out) & 0xFFFFFFFF
    out.extend(struct.pack("<I", patch_crc))
    return bytes(out)


def encode_ips(source: bytes, target: bytes) -> bytes:
    """Encode a classic 24-bit IPS patch for 4 MiB ROMs."""
    if len(source) != len(target):
        raise ValueError("IPS encoder expects equal-size 4 MiB ROM images")
    size = len(source)
    out = bytearray(b"PATCH")
    pos = 0
    while pos < size:
        if source[pos] == target[pos]:
            pos += 1
            continue
        start = pos
        while pos < size and source[pos] != target[pos] and (pos - start) < 0xFFFF:
            pos += 1
        # Avoid encoding an offset equal to ASCII "EOF" (0x454F46).
        if start == 0x454F46:
            start -= 1
        chunk = target[start:pos]
        out.extend(start.to_bytes(3, "big"))
        out.extend(len(chunk).to_bytes(2, "big"))
        out.extend(chunk)
    out.extend(b"EOF")
    return bytes(out)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True, type=Path,
                        help="Path to clean DKC3 USA v1.0 ROM")
    parser.add_argument("--patched", required=True, type=Path,
                        help="Path to locally built patched ROM")
    parser.add_argument("--output", required=True, type=Path,
                        help="Destination .bps or .ips patch file")
    parser.add_argument("--format", choices=("auto", "bps", "ips"),
                        default="auto")
    args = parser.parse_args(argv)

    base = strip_smc_header(args.base.read_bytes())
    patched = strip_smc_header(args.patched.read_bytes())
    if len(base) != EXPECTED_SIZE or len(patched) != EXPECTED_SIZE:
        raise ValueError(
            f"Expected 4 MiB ROMs ({EXPECTED_SIZE} bytes); "
            f"got base={len(base)}, patched={len(patched)}")

    fmt = args.format
    if fmt == "auto":
        fmt = "ips" if args.output.suffix.lower() == ".ips" else "bps"
    payload = encode_bps(base, patched) if fmt == "bps" else encode_ips(base, patched)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(payload)
    print(f"Wrote {fmt.upper()} patch: {args.output} ({len(payload)} bytes)")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        raise SystemExit(1)
