"""Create the public, deterministic v2 compatibility fixture for tests only.

The fixed salt and nonce make this output reproducible and must never be used
for real encryption. Requires cryptography and argon2-cffi.
"""

import hashlib
import struct
import sys
from pathlib import Path

from argon2.low_level import Type, hash_secret_raw
from cryptography.hazmat.primitives.ciphers.aead import AESGCM


ROOT = Path(__file__).resolve().parents[1]
ORIGINAL = ROOT / "tests" / "fixtures" / "v1_sample.bin"
OUTPUT = ROOT / "tests" / "fixtures" / "v2_sample.ccf"
PASSWORD = "m\u00e9moire \u6c34 2026"


def transform_4d(data):
    block = bytearray(data)
    for offset in range(0, len(block), 16):
        for axis in range(4):
            bit = 1 << axis
            for vertex in range(16):
                if vertex & bit == 0:
                    block[offset + (vertex | bit)] ^= block[offset + vertex]
    return bytes(block)


def fixture_bytes():
    header = (b"CCFILE2\0" + bytes((2, 4, 2, 0)) +
              struct.pack("<II", 3, 1024 * 1024) +
              bytes(range(16)) + bytes(range(16, 24)) +
              struct.pack("<II", 65536, 4))
    key = hash_secret_raw(PASSWORD.encode("utf-8"), header[20:36],
                          time_cost=3, memory_cost=65536, parallelism=4,
                          hash_len=32, type=Type.ID, version=19)
    aes = AESGCM(key)
    original = ORIGINAL.read_bytes()
    padded = original + bytes((-len(original)) % 16)
    first_length = struct.pack("<I", len(original))
    first = first_length + aes.encrypt(
        header[36:44] + struct.pack("<I", 0), transform_4d(padded),
        header + struct.pack("<I", 0) + first_length + b"\0")
    final_length = bytes(4)
    final = final_length + aes.encrypt(
        header[36:44] + struct.pack("<I", 1), b"",
        header + struct.pack("<I", 1) + final_length + b"\1")
    return header + first + final


def main():
    expected = fixture_bytes()
    if len(sys.argv) == 2 and sys.argv[1] == "--check":
        if OUTPUT.read_bytes() != expected:
            raise SystemExit("v2 fixture differs from independent generator")
        print("v2 fixture matches independent generator")
    elif len(sys.argv) == 1:
        OUTPUT.write_bytes(expected)
        print(f"Wrote {OUTPUT} (SHA-256 {hashlib.sha256(expected).hexdigest()})")
    else:
        raise SystemExit("Usage: python tools/make_v2_fixture.py [--check]")


if __name__ == "__main__":
    main()
