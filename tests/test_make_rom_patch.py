import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
import zlib


SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "make_rom_patch.py"
SPEC = importlib.util.spec_from_file_location("make_rom_patch", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(MODULE)


def decode_bps(source: bytes, patch: bytes) -> bytes:
    assert patch[:4] == b"BPS1"
    body_end = len(patch) - 12
    src_crc, dst_crc, patch_crc = struct.unpack_from("<III", patch, body_end)
    assert (zlib.crc32(patch[:-4]) & 0xFFFFFFFF) == patch_crc
    assert (zlib.crc32(source) & 0xFFFFFFFF) == src_crc

    pos = 4

    def read_num() -> int:
        nonlocal pos
        val, shift = 0, 1
        while True:
            b = patch[pos]
            pos += 1
            val += (b & 0x7F) * shift
            if b & 0x80:
                return val
            shift <<= 7
            val += shift

    src_size = read_num()
    dst_size = read_num()
    meta_size = read_num()
    assert src_size == len(source)
    pos += meta_size
    out = bytearray()
    while pos < body_end:
        cmd = read_num()
        action = cmd & 3
        length = (cmd >> 2) + 1
        if action == 0:
            out.extend(source[len(out):len(out) + length])
        elif action == 1:
            out.extend(patch[pos:pos + length])
            pos += length
        else:
            raise AssertionError(f"unexpected action {action}")
    assert len(out) == dst_size
    assert (zlib.crc32(out) & 0xFFFFFFFF) == dst_crc
    return bytes(out)


def decode_ips(source: bytes, patch: bytes) -> bytes:
    assert patch[:5] == b"PATCH"
    out = bytearray(source)
    pos = 5
    while pos < len(patch):
        if patch[pos:pos + 3] == b"EOF":
            break
        off = int.from_bytes(patch[pos:pos + 3], "big")
        size = int.from_bytes(patch[pos + 3:pos + 5], "big")
        pos += 5
        out[off:off + size] = patch[pos:pos + size]
        pos += size
    return bytes(out)


class MakeRomPatchTests(unittest.TestCase):
    def test_bps_and_ips_roundtrip(self):
        base = bytearray(b"\x11" * 0x10000)
        target = bytearray(base)
        target[0x0010:0x0014] = b"\x5c\x00\xea\xfe"
        target[0x4000:0x4020] = bytes(range(32))

        bps = MODULE.encode_bps(bytes(base), bytes(target))
        self.assertEqual(decode_bps(bytes(base), bps), bytes(target))

        ips = MODULE.encode_ips(bytes(base), bytes(target))
        self.assertEqual(decode_ips(bytes(base), ips), bytes(target))

    def test_strip_smc_header(self):
        raw = b"\xAA" * MODULE.EXPECTED_SIZE
        headered = (b"\x00" * 512) + raw
        self.assertEqual(len(MODULE.strip_smc_header(headered)),
                         MODULE.EXPECTED_SIZE)
        self.assertEqual(MODULE.strip_smc_header(headered), raw)

    def test_ips_splits_runs_longer_than_65535_bytes(self):
        base = bytearray(b"\x00" * 0x20000)
        target = bytearray(base)
        run_len = 0x10020
        target[0x0100:0x0100 + run_len] = bytes(
            (i * 7 + 3) & 0xFF for i in range(run_len))
        ips = MODULE.encode_ips(bytes(base), bytes(target))
        self.assertEqual(decode_ips(bytes(base), ips), bytes(target))

    def test_unequal_sizes_raise_value_error(self):
        with self.assertRaises(ValueError):
            MODULE.encode_bps(b"\x00" * 16, b"\x00" * 32)
        with self.assertRaises(ValueError):
            MODULE.encode_ips(b"\x00" * 16, b"\x00" * 32)

    def test_main_cli_writes_bps_and_ips(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base = bytearray(b"\x22" * MODULE.EXPECTED_SIZE)
            target = bytearray(base)
            target[0x1000:0x1008] = b"\x01\x02\x03\x04\x05\x06\x07\x08"
            base_path = root / "base.sfc"
            target_path = root / "target.sfc"
            bps_path = root / "out.bps"
            ips_path = root / "out.ips"
            base_path.write_bytes(bytes(base))
            target_path.write_bytes(bytes(target))

            rc = MODULE.main([
                "--base", str(base_path),
                "--patched", str(target_path),
                "--output", str(bps_path),
            ])
            self.assertEqual(rc, 0)
            self.assertEqual(decode_bps(bytes(base), bps_path.read_bytes()),
                             bytes(target))

            rc = MODULE.main([
                "--base", str(base_path),
                "--patched", str(target_path),
                "--output", str(ips_path),
            ])
            self.assertEqual(rc, 0)
            self.assertEqual(decode_ips(bytes(base), ips_path.read_bytes()),
                             bytes(target))


if __name__ == "__main__":
    unittest.main()
