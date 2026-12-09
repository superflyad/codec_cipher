# File-encryption threat model

Status: working draft for the cross-platform desktop product. Review this document whenever the file format, password handling, or storage behavior changes.

## Assets and expected protection

The product must keep file contents confidential and detect unauthorized changes to encrypted files. It must recover the exact original bytes with the correct password, reject wrong passwords and damaged files, and avoid replacing an existing output without an explicit decision. The user is responsible for retaining the password and a safe backup.

## Primary adversary

Assume an attacker obtains a copy of a `.ccf` file, knows the source code and format, and can try passwords offline. The attacker may alter, truncate, reorder, or extend encrypted records and send a crafted file to another user for decryption. Their goal is to read plaintext or induce the app to publish unauthenticated plaintext.

The app must not depend on secrecy of the dimensional transform, header layout, executable, or file extension. The attacker can see the `.ccf` header, size, record boundaries, and any filename or metadata exposed by the operating system.

## Other relevant attackers and failures

| Scenario | Current measure | Remaining work |
| --- | --- | --- |
| Offline password guessing | Fresh salt per file; v2 uses Argon2id with 64 MiB, three passes, and four lanes; v1 retains PBKDF2-HMAC-SHA256 with 600,000 iterations. The desktop can generate a 256-bit random password for storage in a password manager. | Obtain independent review. Human-chosen passwords remain a weak point. |
| Ciphertext edits, record reordering, truncation | AES-256-GCM tags, per-record index in associated data, authenticated final record | Cross-platform fixtures and adversarial tests cover selected cases; fuzz the parser and obtain external review. |
| Encrypted input changes during decryption | A complete first authentication pass precedes plaintext staging, and the write pass authenticates records again. A test changes the final tag between passes and checks rejection and temporary-file cleanup. | Other concurrent changes, malicious filesystems, and crash behavior need broader tests. |
| Nonce reuse | Fresh random salt and nonce prefix per file; increasing record counter | Review random-source and key-lifetime assumptions; keep strict record-count limits. |
| Existing output or output-link attack | Exclusive temporary creation; no-overwrite publish; owner-only temporary permissions on POSIX and a protected current-user ACL on Windows. Linux and macOS first attempt exclusive atomic rename; unsupported filesystems use a no-overwrite hard-link fallback. | Validate on hostile directories, filesystems without persistent ACLs or exclusive rename, network filesystems, and unexpected filesystem errors. |
| Output write or flush failure | Temporary output is removed on ordinary exceptions; POSIX file tests force partial writes with `RLIMIT_FSIZE` and require no published destination or named temp. | Test actual disk exhaustion, quota failures, device errors, Windows write failures, and power loss. |
| Crash during decryption | A complete authentication pass runs before creating a plaintext temporary file; ordinary failures remove staging. Windows marks its owner-only plaintext temp for deletion on handle close before writing. Linux filesystems supporting `O_TMPFILE` use an unnamed inode. macOS volumes supporting descriptor-based clones use an unlinked source file and atomically clone it to the final path after successful decryption. | Windows must clear the delete mark immediately before the no-overwrite handle rename, leaving a short crash window. macOS volumes without clone support and Linux filesystems without `O_TMPFILE` still use named staging that can survive a crash. The hard-link fallback can leave both names between link and unlink. Deletion does not securely erase storage blocks; test other filesystems and design recovery before release. |
| Password exposure | Console echo is disabled during CLI password input and restored even when reading fails; CLI password and confirmation buffers are explicitly erased when their scope ends. Desktop password fields are masked; v2 defines exact UTF-8 password bytes. The desktop resets password fields with `setText` to clear Qt undo history and explicitly erases its UTF-8 conversion and worker password buffer after use. | Iostream and Qt internals may retain other copies; paging, crash dumps, or a compromised endpoint can expose passwords. Legacy v1 non-ASCII console passwords remain environment-dependent. |
| Compromised endpoint | None | Outside the app's confidentiality guarantee; malware or an administrator with access to process memory can obtain secrets. |
| Loss of password or original | The generator requires an explicit saved-password acknowledgement before filling the fields; the UI asks users to keep a backup. | Improve backup/recovery UX. There is no password recovery backdoor. |

## Trust boundaries

The app trusts the operating system's random generator, filesystem APIs, and the chosen crypto provider (Windows CNG or OpenSSL). It does not trust the contents of an input `.ccf` file, password guesses, output path existence checks, or temporary-file names. The desktop UI must treat paths and passwords as user input and keep expensive work away from the UI thread.

## Release decision

Test passes, apparent randomness, and use of AES-256 are supporting evidence. They cannot certify the complete program. Release requires the gates in [product_roadmap.md](product_roadmap.md), including cross-platform adversarial testing and an independent security review. The 4D transform is a reversible encoding with no claimed cryptographic strength.
