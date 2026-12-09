# Independent security review brief

Status: prepared for an external reviewer. No independent review has been completed. Record the exact Git commit SHA and dependency versions when the review begins; `main` continues changing through the preflight gate.

## Product and claim

Project Codec Cipher is an experimental Windows, macOS, and Linux file-encryption app. It accepts a regular file and password, writes a `.ccf` file, and should recover the original bytes exactly. Version 2 writes new files using Argon2id and AES-256-GCM; version 1 remains readable. A reversible 4D transform is public and carries **no claimed security strength**. The primary attacker has the ciphertext, format, and source code and can make offline password guesses or supply malicious `.ccf` files.

The requested review should assess whether the complete implementation supports confidentiality and integrity under that model, and identify conditions that invalidate the claim. Do not infer security from visual randomness, AES key length alone, passing tests, or the dimensional transform.

## Review scope

1. [`src/FileCipher.cpp`](../src/FileCipher.cpp), [`src/DimensionalTransform.cpp`](../src/DimensionalTransform.cpp), [`include/FileCipherFormat.h`](../include/FileCipherFormat.h), [`fuzz/FormatFuzzer.cpp`](../fuzz/FormatFuzzer.cpp), and [`fuzz/DecryptFuzzer.cpp`](../fuzz/DecryptFuzzer.cpp): format parsing, reversible transform, record bounds and counters, key and nonce lifecycle, authentication, error handling, progress and cancellation, and complete-file behavior.
2. [`docs/file_cipher_v1.md`](file_cipher_v1.md) and [`docs/file_cipher_v2.md`](file_cipher_v2.md): cryptographic construction, format ambiguity, version downgrade behavior, password bytes, compatibility, and forward-compatibility policy.
3. [`app/main.cpp`](../app/main.cpp), [`app/desktop_main.cpp`](../app/desktop_main.cpp), and [`app/DesktopWindow.cpp`](../app/DesktopWindow.cpp): password entry, Unicode handling, generated-password flow, secret lifetime, UI thread behavior, and misleading success or failure states.
4. Temporary output handling on local and network filesystems, especially an interrupted decryption that leaves plaintext in a named temporary file, symlink and race behavior, permissions, disk-full errors, and power loss.
5. Build and release dependencies in [`vcpkg.json`](../vcpkg.json), [`CMakeLists.txt`](../CMakeLists.txt), and CI: provider versions, runtime packaging, dependency notices, and reproducibility.

## Reproduction material

- The [threat model](threat_model.md), [security evidence](security_evidence.md), and [product roadmap](product_roadmap.md) state the intended guarantee and known gaps.
- `tests/fixtures/v1_sample.ccf` and `tests/fixtures/v2_sample.ccf` have public passwords and corresponding original bytes. Independent Python code in `tools/make_v1_fixture.py` and `tools/make_v2_fixture.py` regenerates each fixture byte for byte.
- `tools/verify_ccf.py` independently decrypts both versions with Python `cryptography` and `argon2-cffi`; `tools/ci_interop.py` checks fixed and fresh C++ outputs.
- `ctest --test-dir <build-dir> -C Release --output-on-failure` runs C++ tests. The CI sanitizer job fuzzes shared framing for 60 seconds and both v1 and v2 decryption for 120 seconds, retaining the resulting corpus as a run artifact. Instructions for a local run are in [development.md](development.md).

## Requested report

For each finding, provide the affected version and code location, attack preconditions, likely impact, a minimal reproduction when practical, and a suggested correction. Rank findings by severity and distinguish exploitable defects from defense-in-depth suggestions. Specifically address whether a weak human password is the limiting factor in offline guessing, whether any nonce/key reuse or unauthenticated publication path exists, and how crash remnants affect the product claim.

After fixes, re-review affected paths and record which findings are resolved. The product roadmap must remain open until high-severity findings are resolved and release packages have separately passed clean-system testing.
