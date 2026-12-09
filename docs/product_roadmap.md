# Product roadmap: Codec Cipher desktop

Target: a cross-platform desktop application for Windows, macOS, and Linux that encrypts any regular file and restores its exact bytes. The dimensional transform remains an inspectable, reversible research component. Security claims must rest on reviewed cryptography, key handling, and the complete application. This roadmap is distinct from the earlier nested-network laboratory roadmap.

## Current state: prototype

- [x] Versioned `.ccf` v1 format and Windows command-line encrypt/decrypt path.
- [x] 4D transform with an inverse, authenticated chunk records, and exact byte recovery tests.
- [x] Initial security evidence and an independent Python/OpenSSL format verifier.
- [x] Documented the exact v1/v2 record bytes and added separate Python generators that reproduce both fixed compatibility fixtures. External format review remains open.
- [x] Cross-platform AES-GCM backend for v1 validated by Windows, macOS, and Ubuntu CI, including the fixed compatibility fixture.
- [x] Initial Qt desktop target passes Linux and macOS CI build/smoke gates plus a local Windows build/smoke test. A Windows v2 UI round trip with a Unicode password recovered the exact bytes and passed a separate verifier.
- [x] Windows ZIP, Ubuntu 26.04 `.deb`, and macOS app bundle preview packages all pass checksum and launch checks on separate CI runners. The macOS bundle has no linked Homebrew library paths in the tested archive. Release packaging remains open.
- [x] Added build-provenance attestations for the three preview packages and exact source/workflow verification on clean CI runners. Platform signing and release validation remain open.
- [x] The packaged desktop executable performed an exact multi-record binary round trip and rejected a damaged tag on clean Windows, macOS, and Ubuntu runners in [preflight run 48250007500](https://github.com/superflyad/codec_cipher/actions/runs/48250007500). Interactive clean-system testing remains open.
- [x] Record-level progress and cooperative cancellation in the core and desktop UI; cancellation removes its temporary file on ordinary exit.
- [x] Implemented an experimental [v2 format with Argon2id](file_cipher_v2.md) and kept v1 decryption. The independent v2 fixture, RFC known-answer test, and Windows/macOS/Ubuntu core CI pass; independent review remains open.
- [x] Added a desktop generated-password flow using 32 bytes from the operating system RNG and an explicit save acknowledgement. Automated UI tests check Cancel, acknowledgement, and field population on Windows, macOS, and Ubuntu.
- [x] Clang AddressSanitizer and UndefinedBehaviorSanitizer CI pass for file-cipher tests; broader fuzzing remains open.
- [x] CodeQL C++ `security-extended` analysis now builds the core, desktop app, and tests in preflight CI. Two intentional local CLI path-flow alerts are recorded for external review in [security evidence](security_evidence.md); a green analysis job is not a clean security audit.
- [x] Added libFuzzer targets for shared header and record-framing checks and full v1/v2 decryption. CI now allocates 60 and 120 seconds respectively and retains the mutated corpora. Sustained campaigns and broader adversarial tests remain open.
- [x] Prepared an [independent review brief](independent_review_brief.md) with exact source scope, attack questions, reproduction material, and requested finding format. External review remains open.
- [x] Added full-file authentication before creating plaintext output and reauthentication during writing. Linux uses `O_TMPFILE` where supported; macOS uses an unlinked file descriptor and atomic clone publication where supported; Windows marks plaintext staging for deletion on process exit until publication. Crash cleanup on unsupported filesystems and the short Windows publication window remain open.
- [x] Added a 256 MiB streaming recovery test with byte-for-byte comparison; Linux runs it under a 192 MiB address-space cap. Larger sizes and additional storage-failure cases remain open.
- [x] Enabled private vulnerability reporting for the repository and added a [security policy](../SECURITY.md) for confidential findings.
- [x] Automated Qt interaction tests passed on Windows, macOS, and Ubuntu: multi-record binary recovery with a Unicode password, paths beginning with spaces, visible partial progress, wrong-password refusal, and UI cancellation with temporary-file cleanup.
- [x] Added an explicit desktop Tab order and an automated keyboard-focus and accessible-name check. Manual screen-reader testing remains open.
- [ ] Complete screen-reader and keyboard testing, broader UI failure-path testing, and release packaging.
- [ ] Independent security review and release packaging.

## Gate 1: portable and compatible core

- [x] Preserve a fixed v1 compatibility fixture so later backends must still read existing files.
- [ ] Preserve decryption of existing v1 files on every supported operating system; keep the format documented.
- [x] Define a v2 format with explicit UTF-8 password bytes and Argon2id. Preserve v1 password bytes and files; independent review remains open.
- Use a portable, maintained cryptographic library through a narrow backend. Test Windows, macOS, and Linux with the same fixtures and interoperability verifier.
- [x] Create temporary files exclusively and publish without replacing an existing destination.
- [ ] Define cancellation, crash cleanup, temporary-plaintext handling, and behavior on hostile local filesystems.
- Keep the file parser bounded and reject malformed headers and records before expensive allocation.

## Gate 2: desktop experience

- Build a C++ desktop interface for selecting input and output files, encrypting, decrypting, and showing progress and actionable errors.
- Keep passwords out of command lines, logs, crash reports, and ordinary text controls. Support Unicode input consistently across platforms.
- Confirm encryption passwords; never overwrite a destination without a deliberate user action. Explain that lost passwords cannot be recovered.
- Support keyboard navigation, screen readers, and clear success or failure states. Run file work off the UI thread and support cancellation.

## Gate 3: security and quality evidence

- Run unit, compatibility, and cross-platform round-trip tests in CI.
- Add parser fuzzing, sanitizer builds, static analysis, and tests for malicious files, symlinks, permission errors, disk-full failures, interruptions, and files much larger than memory.
- [x] Publish an initial [threat model](threat_model.md).
- [ ] Complete the format specification and commission an independent cryptographic and implementation review; resolve high-severity findings before release.
- State exactly what the dimensional transform does and does not contribute to security. Never use visual randomness or internal complexity scores as proof.

## Gate 4: release

- Produce signed or otherwise verifiable installers/packages for Windows, macOS, and Linux with dependency and license notices. The [preview package notice audit](package_notice_audit.md) identifies current gaps.
- Test install, update, uninstall, and recovery from a prior version on clean machines.
- Publish reproducible release notes, checksums, compatibility fixtures, and a security-contact process.
- Mark the product ready only when every gate has evidence. Until then, label builds as experimental.

## Immediate work

1. Test generated-password handling, keyboard navigation, screen-reader labels, and more UI failure paths on every supported platform.
2. Design crash-safe handling for plaintext temporary files, then test interrupted writes and hostile local filesystems.
3. Run longer parser and full-decryption fuzz campaigns, including low-memory and filesystem-failure cases.
4. Finish clean-system packaging on all three platforms, including dependency notices and release checksums, then obtain independent security review.
