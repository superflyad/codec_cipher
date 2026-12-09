# Security evidence for file formats v1 and v2

Assessment date: 2026-12-08. This page records reproducible evidence for the experimental file cipher. It does not certify the application or prove that it cannot be broken.

## Claim under test

An attacker who obtains only a `.ccf` file and knows the full format and source code should have to defeat AES-256-GCM or guess the password to recover its contents. The claim depends on a strong, unpredictable password, unique nonces, and a correct implementation. The public 4D transform contributes no claimed cryptographic strength.

## Evidence gathered

| Check | Result | What it establishes |
| --- | --- | --- |
| Standard design | Uses AES-256 as specified by [NIST FIPS 197](https://csrc.nist.gov/pubs/fips/197/final) and authenticated GCM as specified by [NIST SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final). | Well studied cryptographic primitives are used. The application itself is not standardized. |
| Key and nonce handling | Source review: a random 16-byte salt and 8-byte nonce prefix per file, a distinct 96-bit nonce per record, and a full 16-byte GCM tag. V1 derives a key with PBKDF2-HMAC-SHA256 at 600,000 iterations; v2 uses Argon2id version 1.3 with 64 MiB, three passes, and four lanes. | The intended parameters and record construction are visible in [`src/FileCipher.cpp`](../src/FileCipher.cpp). This is source review, not a formal proof. |
| Project tests | 12/12 local Windows CTest targets passed with desktop enabled. File tests cover v1 and independent v2 fixtures, Unicode passwords, exact recovery, empty and multi-chunk files, wrong password, header and ciphertext edits, reordered and oversized records, final-tag edits, truncation, trailing bytes, cancellation, and overwrite refusal. The Argon2 library passes an [RFC 9106 known-answer vector](https://www.rfc-editor.org/rfc/rfc9106.html#section-5.3). | Expected behavior on those cases. Tests cannot establish resistance to every attack. |
| Separate implementation | [`tools/verify_ccf.py`](../tools/verify_ccf.py) decrypted v1 and v2 files using Python `cryptography` and `argon2-cffi`, comparing recovered bytes with the original. [`tools/ci_interop.py`](../tools/ci_interop.py) verified a fresh C++ v2 output, a separately generated fixed v2 fixture, and rejection of edited ciphertext. | C++ and a separate implementation agree on tested v1 and v2 outputs. It is not an independent security review. |
| Static analysis | MSVC `/analyze /EHsc` built the current v1/v2 file-cipher test target with no reported analysis warnings; that target then passed its test. | No issue detected by those analyzer rules on that Windows build. The complete desktop app and third-party libraries were not analyzed. It is not an audit. |
| Sanitizer CI | The file-cipher tests passed under Clang AddressSanitizer and UndefinedBehaviorSanitizer in six-job run [48195489728](https://github.com/superflyad/codec_cipher/actions/runs/48195489728). | No sanitizer finding on the exercised paths; full decrypt-path fuzzing and third-party library analysis remain open. |
| Initial parser fuzzing | The shared production header and record-length checks completed 10,000 libFuzzer runs seeded with v1 and v2 fixtures under AddressSanitizer and UndefinedBehaviorSanitizer in [run 48197456073](https://github.com/superflyad/codec_cipher/actions/runs/48197456073). libFuzzer reported 94 coverage edges, 131 features, and no crash. | Bounds and framing checks tolerated this short mutation campaign. It does not test AES-GCM, Argon2, filesystem failures, or the complete decrypt path. Longer campaigns and independent review remain open. |
| Cross-platform CI | All six jobs in run [48199051921](https://github.com/superflyad/codec_cipher/actions/runs/48199051921) passed. The v1 and v2 fixtures, C++ tests, and independent Python interoperability check passed on Windows, macOS, and Ubuntu. Linux and macOS desktop builds, smoke tests, and preview archives also passed. | The same v1 and v2 formats are readable by CNG and OpenSSL backends on tested CI platforms. Windows desktop interaction was checked locally; macOS clean-system packaging and adversarial UI behavior remain open. |
| Windows desktop interaction | The v2 Qt app encrypted and decrypted `tests/fixtures/v1_sample.bin` with the Unicode password `mémoire 水 2026`. Source and recovered SHA-256 hashes matched (`6465E15A96DD01A4911B9879A33315906E38F24F9218650C9CC35A03FA17FB62`), and the separate Python verifier decrypted the UI output. | Confirms a complete v2 UI round trip on Windows and agreement with the separate implementation. Other systems and adversarial UI behavior remain open. |
| Generated password | The core draws 32 random bytes from Windows CNG or OpenSSL and encodes them as 64 hex characters. A Windows UI check found the save dialog reachable, its OK button disabled until the saved-password acknowledgement, and Cancel left the fields empty. | Provides a full-entropy option when the operating system RNG is sound and the user safely stores the password. It does not prevent clipboard, memory, or endpoint compromise. |
| Windows preview ZIP | CPack produced a ZIP with the app, Qt DLLs, transitive DLLs, the platform plugin, Argon2 DLL, and available vcpkg notices. In [run 48201127317](https://github.com/superflyad/codec_cipher/actions/runs/48201127317), a separate Windows runner downloaded the artifact, verified its SHA-256 against the uploaded manifest, checked the required DLLs and platform plugin, and launched the extracted app with `--smoke-test`. | Demonstrates that this preview archive starts without the build job's Qt installation. It does not test interactive use on a clean Windows installation, signing, license completeness, or independent security review. |
| Ubuntu 26.04 preview DEB | CPack generated a `.deb` with dependencies derived by `dpkg-shlibdeps`. In [run 48202641975](https://github.com/superflyad/codec_cipher/actions/runs/48202641975), a separate Ubuntu runner verified the uploaded package's SHA-256, installed it with `apt`, and launched the installed desktop app with `QT_QPA_PLATFORM=offscreen` and `--smoke-test`. | Demonstrates that this package installs with declared dependencies and starts on the tested Ubuntu runner. It does not establish compatibility with other distributions or releases, interactive desktop behavior, or a signed release. |
| Cancellation | File tests cancel encryption and decryption after one data record, require an explicit cancellation result, and check that neither a destination nor a temporary file remains. | Confirms ordinary cancellation cleanup for the tested path; process crashes and power loss still need a separate design. |
| Full-file preflight | Decryption authenticates all records and the final tag before creating a plaintext temporary file, then reauthenticates while writing. A Windows test with a damaged final tag observed progress through data records without any plaintext temporary file. The v1/v2 core tests passed on Windows, macOS, and Ubuntu in [run 48199051921](https://github.com/superflyad/codec_cipher/actions/runs/48199051921). | Wrong passwords and static tampering cannot create plaintext output before the complete first pass succeeds. A crash during the second pass can still leave a temporary plaintext file. |

Commands used:

```powershell
cmake --build build-desktop-windows --config Release
ctest --test-dir build-desktop-windows -C Release --output-on-failure
python tools/verify_ccf.py encrypted.ccf original.bin
python tools/make_v2_fixture.py --check
python tools/ci_interop.py build-desktop-windows/Release/codec_cipher.exe
```

The independent verifier requires the pinned packages in `tools/requirements-verify.txt`. It accepts ASCII passwords for v1 and exact UTF-8 passwords for v2. A fixed v2 fixture uses a public Unicode password; its deterministic salt and nonce are only for interoperability testing.

## Security limits

- AES-256 has an estimated **maximum** 256-bit security strength under NIST's [key-management guidance](https://csrc.nist.gov/pubs/sp/800/57/pt1/r5/final). A password-derived key is limited by the unpredictability of the password. V1 PBKDF2 and v2 Argon2id slow guessing but cannot turn a weak password into a strong one. A password manager generated passphrase or random key material is needed for a strong offline-attack margin.
- GCM's protection depends on nonce uniqueness; [NIST explicitly calls reuse dangerous](https://nvlpubs.nist.gov/nistpubs/Legacy/SP/nistspecialpublication800-38D.pdf). The code uses a fresh salt and nonce prefix per file and a record counter, but the randomness and whole-system behavior are not independently audited.
- An encrypted file reveals its format and approximate size. A decrypted temporary file may survive a crash. A compromised computer or stolen password defeats this protection.
- Microsoft validates cryptographic **modules**, not this application; [Microsoft's FIPS guidance](https://learn.microsoft.com/en-us/windows/security/security-foundations/certification/fips-140-validation) says application compliance requires its own assessment. No FIPS, CAVP, or independent security certification is claimed for Codec Cipher.
- The initial framing fuzz run is short and narrow. The complete decrypt path, password entry, temporary-file handling, and 4D transformation have not had an independent security audit or extended fuzzing campaign. These are outstanding before using the prototype for high-value data.
- Private vulnerability reporting is enabled on the repository, and [SECURITY.md](../SECURITY.md) describes how to submit a confidential finding. This is a reporting channel, not a completed independent review.

## Practical conclusion

The evidence supports a working authenticated-encryption prototype with cross-implementation agreement on tested inputs. It does **not** establish a quantified break cost for a human-chosen password or prove the application safe against all attackers. The next meaningful assurance step is an external cryptographic and implementation review, including fuzzing the file parser and testing on hostile local filesystems.
