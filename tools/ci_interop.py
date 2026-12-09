"""Check both fixed formats and a fresh C++ v2 file with a second implementation."""

import subprocess
import sys
import tempfile
from pathlib import Path

from cryptography.exceptions import InvalidTag

from make_v1_fixture import fixture_bytes as v1_fixture_bytes
from make_v2_fixture import fixture_bytes as v2_fixture_bytes
from verify_ccf import verify


ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests" / "fixtures"


def main():
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python tools/ci_interop.py <codec_cipher executable>")
    executable = Path(sys.argv[1]).resolve()
    original = FIXTURES / "v1_sample.bin"
    if (FIXTURES / "v1_sample.ccf").read_bytes() != v1_fixture_bytes():
        raise RuntimeError("v1 fixture differs from independent generator")
    if (FIXTURES / "v2_sample.ccf").read_bytes() != v2_fixture_bytes():
        raise RuntimeError("v2 fixture differs from independent generator")
    if not verify(FIXTURES / "v1_sample.ccf", original, "demo passphrase 2026"):
        raise RuntimeError("independent v1 verifier disagrees with the fixture")
    password = "m\u00e9moire \u6c34 2026"
    if not verify(FIXTURES / "v2_sample.ccf", original, password):
        raise RuntimeError("independent v2 verifier disagrees with the fixture")
    with tempfile.TemporaryDirectory(prefix="codec_cipher_interop_") as directory:
        encrypted = Path(directory) / "fresh.ccf"
        completed = subprocess.run(
            [str(executable), "encrypt", str(original), str(encrypted)],
            input=((password + "\n") * 2).encode("utf-8"),
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30,
            check=False,
        )
        if completed.returncode != 0:
            raise RuntimeError(f"C++ encryption failed: {completed.stderr.decode(errors='replace')}")
        if not verify(encrypted, original, password):
            raise RuntimeError("independent verifier disagrees with fresh C++ v2 output")
        damaged = Path(directory) / "damaged.ccf"
        data = bytearray(encrypted.read_bytes())
        data[52 + 4] ^= 1
        damaged.write_bytes(data)
        try:
            verify(damaged, original, password)
        except InvalidTag:
            pass
        else:
            raise RuntimeError("independent verifier accepted edited ciphertext")
    print("Independent v1/v2 interoperability and tamper checks passed")


if __name__ == "__main__":
    main()
