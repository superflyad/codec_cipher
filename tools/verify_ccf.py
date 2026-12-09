"""Verify a v1 or v2 .ccf file against a known original with separate libraries.

Requires the third-party Python ``cryptography`` and ``argon2-cffi`` packages. This is an
interoperability check using its AES-GCM implementation; it is not a security
audit. No decrypted output file is written.
"""

import getpass
import hashlib
import struct
import sys
from pathlib import Path

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from argon2.low_level import Type, hash_secret_raw

V1_HEADER_SIZE = 44
V2_HEADER_SIZE = 52
CHUNK_SIZE = 1024 * 1024
ITERATIONS = 600000


def read_exact(stream, length):
    data = stream.read(length)
    if len(data) != length:
        raise ValueError("truncated file")
    return data


def inverse_4d(data):
    block = bytearray(data)
    for offset in range(0, len(block), 16):
        for axis in range(3, -1, -1):
            bit = 1 << axis
            for vertex in range(16):
                if vertex & bit == 0:
                    block[offset + (vertex | bit)] ^= block[offset + vertex]
    return block


def verify(ccf_path, original_path, password):
    with Path(ccf_path).open("rb") as encrypted, Path(original_path).open("rb") as original:
        prefix = read_exact(encrypted, 8)
        if prefix == b"CCFILE1\0":
            header = prefix + read_exact(encrypted, V1_HEADER_SIZE - 8)
            version = 1
        elif prefix == b"CCFILE2\0":
            header = prefix + read_exact(encrypted, V2_HEADER_SIZE - 8)
            version = 2
        else:
            raise ValueError("unsupported or damaged header")
        if version == 1:
            if (header[8:12] != bytes((1, 4, 1, 0)) or
                    struct.unpack_from("<II", header, 12) != (ITERATIONS, CHUNK_SIZE)):
                raise ValueError("unsupported or damaged header")
            key = hashlib.pbkdf2_hmac(
                "sha256", password.encode("ascii"), header[20:36], ITERATIONS, dklen=32
            )
        else:
            if (header[8:12] != bytes((2, 4, 2, 0)) or
                    struct.unpack_from("<II", header, 12) != (3, CHUNK_SIZE) or
                    struct.unpack_from("<II", header, 44) != (65536, 4)):
                raise ValueError("unsupported or damaged header")
            key = hash_secret_raw(password.encode("utf-8"), header[20:36],
                                  time_cost=3, memory_cost=65536, parallelism=4,
                                  hash_len=32, type=Type.ID, version=19)
        aes = AESGCM(key)
        index = 0
        while True:
            length_bytes = read_exact(encrypted, 4)
            length = struct.unpack("<I", length_bytes)[0]
            if length > CHUNK_SIZE or index > 0xFFFFFFFF or (length and index == 0xFFFFFFFF):
                raise ValueError("invalid record length or index")
            padded = (length + 15) & ~15
            payload_and_tag = read_exact(encrypted, padded + 16)
            nonce = header[36:44] + struct.pack("<I", index)
            aad = header + struct.pack("<I", index) + length_bytes + bytes((length == 0,))
            transformed = aes.decrypt(nonce, payload_and_tag, aad)
            if length == 0:
                if encrypted.read(1):
                    raise ValueError("trailing bytes")
                return not original.read(1)
            recovered = inverse_4d(transformed)
            if any(recovered[length:]):
                raise ValueError("invalid padding")
            if recovered[:length] != read_exact(original, length):
                return False
            index += 1


def main():
    if len(sys.argv) != 3:
        print("Usage: python tools/verify_ccf.py <encrypted.ccf> <original-file>", file=sys.stderr)
        return 2
    if not sys.stdin.isatty():
        sys.stdin.reconfigure(encoding="utf-8")
    password = getpass.getpass("Password: ") if sys.stdin.isatty() else sys.stdin.readline().rstrip("\r\n")
    try:
        if verify(sys.argv[1], sys.argv[2], password):
            print("PASS: independent AES-GCM decryption matches the original byte for byte")
            return 0
        print("FAIL: recovered bytes differ from the original", file=sys.stderr)
    except InvalidTag:
        print("FAIL: authentication tag mismatch", file=sys.stderr)
    except (OSError, ValueError, UnicodeError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
