# Security evidence for file format v1

Assessment date: 2026-12-08. This page records reproducible evidence for the Windows prototype. It does not certify the application or prove that it cannot be broken.

## Claim under test

An attacker who obtains only a `.ccf` file and knows the full format and source code should have to defeat AES-256-GCM or guess the password to recover its contents. The claim depends on a strong, unpredictable password, unique nonces, and a correct implementation. The public 4D transform contributes no claimed cryptographic strength.

## Evidence gathered

| Check | Result | What it establishes |
| --- | --- | --- |
| Standard design | Uses AES-256 as specified by [NIST FIPS 197](https://csrc.nist.gov/pubs/fips/197/final) and authenticated GCM as specified by [NIST SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final). | Well studied cryptographic primitives are used. The application itself is not standardized. |
| Key and nonce handling | Source review: Windows CNG random salt and nonce prefix, PBKDF2-HMAC-SHA256 with 600,000 iterations, a different 96-bit nonce per record, and a full 16-byte tag. | The intended parameters and record construction are visible in [`src/FileCipher.cpp`](../src/FileCipher.cpp). This is a source review, not a formal proof. |
| Project tests | 11/11 CTest targets passed. File tests cover exact recovery, empty and multi-chunk files, wrong password, header and ciphertext edits, final-tag edits, truncation, trailing bytes, and overwrite refusal. | Expected behavior on those cases. Tests cannot establish resistance to every attack. |
| Separate implementation | [`tools/verify_ccf.py`](../tools/verify_ccf.py) decrypted both a small sample and a 1,048,607-byte two-record file using Python `cryptography`/OpenSSL and compared every recovered byte with the original. It rejected a tampered sample. | CNG and a separate AES-GCM implementation agree on the format and output for tested files. |
| Static analysis | MSVC `/analyze /EHsc` built the file-cipher test target and full executable with no reported analysis warnings. | No issue detected by those analyzer rules on that build. It is not an audit. |
| Cross-platform CI | The v1 core and compatibility fixture pass on Windows, macOS, and Ubuntu. Qt desktop build/smoke and preliminary archive creation pass on macOS and Ubuntu. | The same file format is readable by CNG and OpenSSL backends on tested CI platforms. Windows desktop interaction was checked locally; clean-system packaging and adversarial UI behavior remain open. |
| Windows desktop interaction | A locally built Qt desktop app encrypted `tests/fixtures/v1_sample.bin`, decrypted the result, and produced matching SHA-256 hashes (`6465E15A96DD01A4911B9879A33315906E38F24F9218650C9CC35A03FA17FB62`). Its startup smoke test passes after the Windows platform plugin is copied beside the executable. | Confirms one complete UI round trip on Windows. It does not cover other filesystems, operating systems, or adversarial UI behavior. |
| Preliminary Windows archive | CPack produced a ZIP with the app, Qt DLLs, transitive DLLs, and the platform plugin. The extracted executable returned success from `--smoke-test`. | Shows that this local archive can launch on the build machine. Clean-machine installation, notices, signing, and independent review remain open. |
| Cancellation | File tests cancel encryption and decryption after one data record, require an explicit cancellation result, and check that neither a destination nor a temporary file remains. | Confirms ordinary cancellation cleanup for the tested path; process crashes and power loss still need a separate design. |

Commands used:

```powershell
cmake --build build-cipher-v1 --config Release
ctest --test-dir build-cipher-v1 -C Release --output-on-failure
cmake -S . -B build-cipher-analysis -G "Visual Studio 18 2026" -A x64 "-DCMAKE_CXX_FLAGS=/analyze /EHsc"
cmake --build build-cipher-analysis --target codec_cipher file_cipher_tests --config Release
python tools/verify_ccf.py encrypted.ccf original.bin
```

The independent verifier requires the Python `cryptography` package and currently supports ASCII passwords so that password bytes match across Windows console code pages.

## Security limits

- AES-256 has an estimated **maximum** 256-bit security strength under NIST's [key-management guidance](https://csrc.nist.gov/pubs/sp/800/57/pt1/r5/final). A password-derived key is limited by the unpredictability of the password. PBKDF2 slows guessing but cannot turn a weak password into a strong one. A password manager generated passphrase or random key material is needed for a strong offline-attack margin.
- GCM's protection depends on nonce uniqueness; [NIST explicitly calls reuse dangerous](https://nvlpubs.nist.gov/nistpubs/Legacy/SP/nistspecialpublication800-38D.pdf). The code uses a fresh salt and nonce prefix per file and a record counter, but the randomness and whole-system behavior are not independently audited.
- An encrypted file reveals its format and approximate size. A decrypted temporary file may survive a crash. A compromised computer or stolen password defeats this protection.
- Microsoft validates cryptographic **modules**, not this application; [Microsoft's FIPS guidance](https://learn.microsoft.com/en-us/windows/security/security-foundations/certification/fips-140-validation) says application compliance requires its own assessment. No FIPS, CAVP, or independent security certification is claimed for Codec Cipher.
- The format parser, password entry, temporary-file handling, and 4D transformation have not had an independent security audit or fuzzing campaign. These are outstanding before using the prototype for high-value data.

## Practical conclusion

The evidence supports a working authenticated-encryption prototype with cross-implementation agreement on tested inputs. It does **not** establish a quantified break cost for a human-chosen password or prove the application safe against all attackers. The next meaningful assurance step is an external cryptographic and implementation review, including fuzzing the file parser and testing on hostile local filesystems.
