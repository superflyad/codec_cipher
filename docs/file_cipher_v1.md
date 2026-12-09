# Project Codec Cipher: file format v1

This is the first arbitrary-file prototype for conventional Windows, macOS, and Linux computers. It handles bytes, including empty files and files larger than one chunk, without interpreting their file type. New encryption uses [format v2](file_cipher_v2.md) by default; this document describes the still-supported v1 format. The product remains experimental and unaudited.

See [the current security evidence](security_evidence.md) for verification results and outstanding work.

## Transform and encryption

Each 16-byte block maps to the 16 vertices of a four-dimensional hypercube. Vertex index `0..15` is its four-bit coordinate. For each of four axes, an edge copies a low-side byte into its high-side neighbor with XOR. The inverse runs the axes backward. A partial final block inside a record is zero-padded to 16 bytes; the authenticated record length restores the exact byte count.

Precisely, for axes `0, 1, 2, 3` in that order, let `bit = 1 << axis` and visit vertices `0..15` in ascending order. Whenever `vertex & bit == 0`, set `block[vertex | bit] ^= block[vertex]` in place. Apply this to each 16-byte block independently. The inverse uses the same vertex rule with axes `3, 2, 1, 0`. Padding bytes are appended as zeros **before** the transform and must be zeros again after the inverse.

This transform is public, linear, and reversible. It is **not** claimed to add cryptographic security. AES-256-GCM, supplied by Windows CNG or OpenSSL, encrypts and authenticates the transformed bytes. A fresh 16-byte random salt and 8-byte random nonce prefix are generated for every file. PBKDF2-HMAC-SHA256 with 600,000 iterations derives the 256-bit AES key from the password and salt. Each record uses a distinct 96-bit nonce consisting of the prefix and a 32-bit record index. The full header, index, original record length, and final-record marker are authenticated as associated data. Tags are 16 bytes.

## Binary layout

All integers are unsigned little-endian.

| Offset | Bytes | Meaning |
| --- | ---: | --- |
| 0 | 8 | `CCFILE1` followed by a zero byte |
| 8 | 1 | Format version: `1` |
| 9 | 1 | Transform dimension: `4` |
| 10 | 1 | KDF: `1` (PBKDF2-HMAC-SHA256) |
| 11 | 1 | Reserved zero |
| 12 | 4 | PBKDF2 iterations: `600000` |
| 16 | 4 | Maximum plaintext chunk size: `1048576` |
| 20 | 16 | Random salt |
| 36 | 8 | Random nonce prefix |

After the 44-byte header, each data record has a four-byte original length (1 through 1,048,576), a ciphertext of that length rounded up to a multiple of 16, and a 16-byte GCM tag. A final record has a zero length and a 16-byte tag over an empty payload. The final record authenticates the end of the stream; missing, reordered, modified, or extra records are rejected. At most 2³²−1 data records may be written, plus the final record.

## Exact record construction

For data record index `i`, starting at zero, let `L` be the unpadded plaintext byte count. `LE32(x)` means a four-byte unsigned little-endian encoding of `x`. Append `(-L) mod 16` zero bytes, apply the transform above, and encrypt the result with AES-256-GCM. The 12-byte nonce is the eight header bytes at offsets `36..43` followed by `LE32(i)`. The associated data is the **entire 44-byte header** followed by `LE32(i) || LE32(L) || 0x00`. Write `LE32(L) || ciphertext || tag`, with the full 16-byte tag. GCM does not add padding: ciphertext length is exactly the transformed, padded length.

After `n` data records, write a final record at index `n` using the same key and nonce construction, an empty plaintext and ciphertext, and associated data `header || LE32(n) || LE32(0) || 0x01`. The final record is exactly `LE32(0) || tag`, or 20 bytes. A decoder must authenticate that tag and reject any bytes after it. Data records may use indices `0..2³²−2`; the final record may use `0..2³²−1`. Empty input therefore consists of the header and a final record at index zero. The password bytes supplied to v1 PBKDF2 are used unchanged; portable v1 interoperability is defined for ASCII passwords because legacy non-ASCII entry depended on the caller's environment.

The requested output path is created only after all tags and the final record verify. Decryption first verifies the complete file without creating plaintext output, then rereads and reauthenticates it while writing to a temporary file in the destination directory. The second pass detects changes between passes. Temporary files are created exclusively, with owner-only permissions on POSIX systems; publication refuses to replace an existing destination. Temporary plaintext can remain on disk after a crash during the second pass or if the operating system cannot remove it; use an appropriate destination for sensitive data.

## Security boundaries

- A strong, unique password matters. PBKDF2 slows password guessing but does not make a weak password strong. Format v2 uses Argon2id for new files; existing v1 files retain PBKDF2.
- File names, paths, approximate length, modification times, and temporary-file activity are not hidden. The `.ccf` file reveals the format header and padded record sizes.
- AES-GCM nonce uniqueness is required. The random salt creates a new derived key per file; the random nonce prefix and incrementing index give unique nonces within a file. Never manually reuse a derived key and nonce pair in another implementation.
- Authentication detects wrong passwords and file tampering. It does not protect a machine whose password, process memory, or decrypted output is already compromised.
- No claim is made that the 4D transform is “uncrackable” or stronger than AES-256-GCM. Any such claim would need public cryptanalysis and independent review.

## Verification

`file_cipher_tests` checks the transform inverse, exact byte recovery for empty, partial-block, Unicode-named, and multi-chunk inputs, plus wrong-password, ciphertext and header tampering, reordered and oversized records, final-tag tampering, truncation, trailing data, cancellation, and existing-output rejection. Run it with `ctest --test-dir build-cipher-v1 -C Release --output-on-failure` after building.

`tests/fixtures/v1_sample.ccf` is a fixed compatibility file with the known public password `demo passphrase 2026`. Its corresponding original is `tests/fixtures/v1_sample.bin`. The fixture contains no private data.

`python tools/make_v1_fixture.py --check` independently regenerates this fixture from the public password, fixed test-only salt and nonce prefix, and original bytes. The expected fixture SHA-256 is `150574dc608378cc5787f5c494141da43783b6a6c580ef701150473b50df093b`. Never reuse the fixture's salt or nonce prefix for a real file.

The file API accepts an optional progress callback and cooperative cancellation flag. Encryption progress counts input bytes; decryption maps its verify and write passes into the same 0-to-total progress scale. Cancellation throws `Operation cancelled` and removes the temporary output on ordinary exit; it does not solve the crash-remnant risk described in the threat model. Neither option changes the v1 on-disk format.

The optional [`tools/verify_ccf.py`](../tools/verify_ccf.py) reads v1 and v2 with Python's `cryptography` and `argon2-cffi` packages and compares decrypted bytes directly with a known original. Run `python tools/verify_ccf.py encrypted.ccf original.bin`; it prompts for the password and writes no plaintext file. This checks interoperability, not resistance to attacks. The verifier accepts ASCII passwords for v1 and exact UTF-8 passwords for v2.
