"""Regenerate the public v1 compatibility fixture without the C++ writer.

The fixed salt and nonce prefix are for this test fixture only. Real encryption
must draw fresh randomness for every file. Requires cryptography.
"""

import hashlib
import struct
import sys
from pathlib import Path

from cryptography.hazmat.primitives.ciphers.aead import AESGCM


ROOT = Path(__file__).resolve().parents[1]
ORIGINAL = ROOT / "tests" / "fixtures" / "v1_sample.bin"
OUTPUT = ROOT / "tests" / "fixtures" / "v1_sample.ccf"
PASSWORD = b"demo passphrase 2026"
SALT = bytes.fromhex("2097be9ebc9806ace89df2e7d9bc00b3")
NONCE_PREFIX = bytes.fromhex("f0e36afceb800b4d")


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
    header = (b"CCFILE1\0" + bytes((1, 4, 1, 0)) +
              struct.pack("<II", 600000, 1024 * 1024) + SALT + NONCE_PREFIX)
    key = hashlib.pbkdf2_hmac("sha256", PASSWORD, SALT, 600000, dklen=32)
    aes = AESGCM(key)
    original = ORIGINAL.read_bytes()
    padded = original + bytes((-len(original)) % 16)
    first_length = struct.pack("<I", len(original))
    first = first_length + aes.encrypt(
        NONCE_PREFIX + struct.pack("<I", 0), transform_4d(padded),
        header + struct.pack("<I", 0) + first_length + b"\0")
    final_length = bytes(4)
    final = final_length + aes.encrypt(
        NONCE_PREFIX + struct.pack("<I", 1), b"",
        header + struct.pack("<I", 1) + final_length + b"\1")
    return header + first + final


def main():
    expected = fixture_bytes()
    if len(sys.argv) == 2 and sys.argv[1] == "--check":
        if OUTPUT.read_bytes() != expected:
            raise SystemExit("v1 fixture differs from independent generator")
        print("v1 fixture matches independent generator")
    elif len(sys.argv) == 1:
        OUTPUT.write_bytes(expected)
        print(f"Wrote {OUTPUT} (SHA-256 {hashlib.sha256(expected).hexdigest()})")
    else:
        raise SystemExit("Usage: python tools/make_v1_fixture.py [--check]")


if __name__ == "__main__":
    main()
