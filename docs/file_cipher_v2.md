# Project Codec Cipher: file format v2

Status: experimental implementation, pending independent security review. The desktop and CLI write v2 by default; both still decrypt v1 files using their original password bytes.

## Why a new version

Version 1 uses PBKDF2-HMAC-SHA256 with 600,000 iterations and leaves non-ASCII password encoding dependent on the caller. Version 2 defines password bytes precisely and uses a memory-hard KDF. The reversible 4D transform remains a public encoding step; it contributes no claimed cryptographic strength.

## Construction

- Password input is the exact UTF-8 byte sequence of the entered Unicode string. No case folding or Unicode normalization is performed. Visually similar strings with different code points are different passwords. A future normalization change would require a new format version.
- Derive the raw 32-byte key with Argon2id version 1.3, a fresh 16-byte salt, 64 MiB of memory, three passes, and four lanes. The optional Argon2 secret and associated-data inputs are empty. These parameters follow the memory-constrained recommendation in [RFC 9106](https://www.rfc-editor.org/rfc/rfc9106.html#section-4). The current build links the Argon2 reference C implementation; tests check its [RFC 9106 vector](https://www.rfc-editor.org/rfc/rfc9106.html#section-5.3), and a separate Python Argon2id implementation verifies a generated v2 file.
- Encrypt each transformed record with AES-256-GCM, a fresh random eight-byte nonce prefix plus a four-byte record index, the full header and record metadata as associated data, and a 16-byte tag. Keep the authenticated final record and strict 1 MiB record limit from v1.
- Never derive a v2 key using v1's PBKDF2 path or reinterpret a v1 password. Decrypt chooses the algorithm only from an exactly validated format version and KDF identifier.

## 52-byte header

All integers are unsigned little-endian. Every field is authenticated as GCM associated data.

| Offset | Bytes | Meaning | Accepted value |
| --- | ---: | --- | --- |
| 0 | 8 | Magic | `CCFILE2\0` |
| 8 | 1 | Format version | 2 |
| 9 | 1 | Transform | 4 (current reversible 4D transform) |
| 10 | 1 | KDF | 2 (Argon2id v1.3) |
| 11 | 1 | Flags | 0 |
| 12 | 4 | Argon2 passes | 3 |
| 16 | 4 | Chunk size | 1,048,576 bytes |
| 20 | 16 | Random salt | any bytes |
| 36 | 8 | Random nonce prefix | any bytes |
| 44 | 4 | Argon2 memory | 65,536 KiB |
| 48 | 4 | Argon2 lanes | 4 |

The implementation accepts only these exact cost values. That bounds attacker-controlled memory and CPU use during decryption. A later cost policy would need a new, explicit accepted-value set while retaining an upper bound. The nonce counter is limited to 32 bits; encryption rejects any input that would consume the final-record counter.

Records retain v1's [exact record construction](file_cipher_v1.md#exact-record-construction): four-byte original length, ciphertext of the 16-byte padded and transformed data, and a 16-byte tag. A zero original length denotes the authenticated final record. The per-record nonce is `header[36:44] || LE32(index)`. Associated data is the full 52-byte header followed by `LE32(index) || LE32(original_length) || final_flag`, where `final_flag` is exactly one byte: `0x00` for data and `0x01` for the final record. The final record has no ciphertext, and bytes after it are invalid. The same index limit and zero-padding validation apply to both versions.

## Compatibility and validation

1. Independent Python code regenerates both fixed fixtures and compares their complete bytes with the checked-in files. The v2 fixture uses a public Unicode password, then C++ decrypts it and compares byte for byte with the original. The fixtures' fixed salts and nonces are for tests only.
2. Runtime tests cover empty input, partial blocks, multiple records, wrong passwords, header and ciphertext changes, malformed records, and cancellation. A separate Python verifier reads v1 and v2 outputs produced by C++.
3. Header validation rejects unsupported Argon2 cost values before allocating the KDF memory. Sanitizer-backed fuzz targets exercise shared framing and full v1/v2 decryption paths in CI; low-memory behavior and sustained campaigns remain release work.
4. Decryption verifies all records and the final tag before creating a plaintext temporary file, then rereads and reauthenticates while writing. This prevents a static wrong-password or damaged file from leaving partial plaintext if the process crashes during verification. A crash during the write pass can still leave plaintext in the temporary file.
5. Independent cryptographic and implementation review is still required. Migration must decrypt a v1 file and write a separate v2 file without replacing either original.

Argon2id and AES-GCM do not make a human-chosen password unguessable. A generated, unique password remains necessary for a strong offline-attack margin.
