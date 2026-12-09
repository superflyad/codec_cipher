# Preview package notice audit

Status: incomplete. This inventory reflects the actual archives from
[preflight run 48222363810](https://github.com/superflyad/codec_cipher/actions/runs/48222363810)
with the pinned Qt 6.8.3 SDK. It is not a claim of license compliance. Recheck
the exact binaries and their notices before public release.

| Artifact | Bundled non-project components observed | Notice material in the inspected artifact | Remaining gap |
| --- | --- | --- | --- |
| Windows ZIP | Qt Core, GUI, Widgets, Windows platform plugin, Argon2 | Qt Base 6.8.3's 37 license texts and binary SDK SPDX file; Argon2 notice from vcpkg | Map the SDK's embedded third-party components and LGPL obligations to shipped binaries, then verify the notice set with an independent license review. |
| macOS app archive | Qt Core, GUI, Widgets, Concurrent, D-Bus, Cocoa and offscreen plugins; `libargon2.1.dylib`; `libcrypto.3.dylib` | Qt Base 6.8.3's 37 license texts and binary SDK SPDX file | The inspected archive lacks Argon2 and OpenSSL license texts. The next preview packages upstream texts and checks their hashes on a fresh runner. Qt component and LGPL obligations still need review. |
| Ubuntu 26.04 DEB | The app executable; Qt, OpenSSL, Argon2, and other libraries are system package dependencies | Project copyright under `/usr/share/doc/project-codec-cipher/copyright` | Check Debian dependency metadata and notice obligations again for the exact release build. |

The [Qt 6.8 licensing page](https://doc.qt.io/qt-6.8/licensing.html) and
[Qt third-party inventory](https://doc.qt.io/qt-6.8/licenses-used-in-qt.html)
describe the Qt obligations. The bundled macOS Argon2 library comes from the
[20190702 reference source](https://github.com/P-H-C/phc-winner-argon2/tree/20190702),
licensed under CC0-1.0 or Apache-2.0. [OpenSSL 3.x uses
Apache-2.0](https://www.openssl-library.org/source/license/). The upstream
license texts and their provenance are in `third_party/argon2-20190702` and
`third_party/openssl-3`. [Debian Policy section
12.5](https://www.debian.org/doc/debian-policy/ch-docs.html#copyright-information)
specifies the package-specific copyright location.

The Qt license texts and SDK SPDX file are version-matched starting points,
not a substitute for identifying which embedded components are present and
meeting their specific attribution and source or relinking obligations. The
Homebrew OpenSSL version can change independently of this package; a release
SBOM must record the exact binary version. The preview packages remain
experimental until these obligations and the release gates in
[product_roadmap.md](product_roadmap.md) are complete.
