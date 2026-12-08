# Proposed `.ccf` v2 format

Status: design draft for review. No v2 writer or reader exists yet. Existing v1 files must remain decryptable by their original password bytes.

## Why a new version

Version 1 uses PBKDF2-HMAC-SHA256 with 600,000 iterations and leaves non-ASCII password encoding dependent on the caller. Version 2 should define password bytes precisely and use a memory-hard KDF. The reversible 4D transform remains a public encoding step; it contributes no claimed cryptographic strength.

## Proposed construction

- Password input is the exact UTF-8 byte sequence of the entered Unicode string. No case folding or Unicode normalization is performed. The UI must tell users that visually similar strings with different code points are different passwords. A future normalization change would require a new format version.
- Derive a 32-byte key with Argon2id version 1.3, a fresh 16-byte salt, 64 MiB of memory, three passes, and four lanes. These parameters follow the memory-constrained recommendation in [RFC 9106](https://www.rfc-editor.org/rfc/rfc9106.html#section-4). Choose a maintained implementation that exposes these exact parameters and verify it against RFC vectors and an independent implementation before enabling v2 encryption.
- Encrypt each transformed record with AES-256-GCM, a fresh random eight-byte nonce prefix plus a four-byte record index, the full header and record metadata as associated data, and a 16-byte tag. Keep the authenticated final record and strict 1 MiB record limit from v1.
- Never derive a v2 key using v1's PBKDF2 path or reinterpret a v1 password. Decrypt chooses the algorithm only from an exactly validated format version and KDF identifier.

## Proposed 52-byte header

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

The first implementation should accept only these exact cost values. That bounds attacker-controlled memory and CPU use during decryption. A later cost policy can define a small, explicit set of accepted values while retaining an upper bound. The nonce counter is limited to 32 bits; encryption rejects any input that would consume the final-record counter.

Records retain v1's layout: four-byte original length, ciphertext of the 16-byte padded and transformed data, and a 16-byte tag. A zero original length denotes the authenticated final record. The per-record nonce is `header[36:44] || LE32(index)`. Associated data is the full 52-byte header followed by `LE32(index) || LE32(original_length) || final_flag`.

## Compatibility and validation gates

1. Keep the fixed v1 fixture and its public password as a permanent decryption test on Windows, macOS, and Linux.
2. Add fixed v2 fixtures for ASCII and non-ASCII passwords, empty input, partial blocks, and multiple records. Verify exact bytes with a second implementation.
3. Test wrong passwords; edits to every header field, ciphertext, and final tag; truncated, reordered, oversized, and trailing records; and cancellation before publication.
4. Check Argon2 cost and memory pressure on low-memory systems. Confirm that a damaged header is rejected before KDF allocation.
5. Obtain independent cryptographic and implementation review before v2 becomes the default writer. Migration should decrypt a v1 file and write a separate v2 file without replacing either original.

This proposal does not claim that Argon2id or AES-GCM makes a human-chosen password unguessable. A generated, unique password remains necessary for a strong offline-attack margin.
