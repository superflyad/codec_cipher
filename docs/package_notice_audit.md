# Preview package notice audit

Status: incomplete. This is an inventory of the preview artifacts from [preflight run 48217411947](https://github.com/superflyad/codec_cipher/actions/runs/48217411947), not a statement of license compliance. Recheck the exact binaries and their notices before any public release.

| Artifact | Bundled non-project components observed | Notice files observed in the artifact | Gap |
| --- | --- | --- | --- |
| Windows ZIP | Qt Core, GUI, Widgets, and Windows platform plugin; Argon2 | Project `LICENSE`; `argon2.txt` | The packaged Qt SDK and its included third-party code need matching notices. The vcpkg notice path is present only for dependencies actually installed by vcpkg. |
| macOS app archive | Qt Core, GUI, Widgets, Concurrent, D-Bus, Cocoa and offscreen plugins; Argon2, OpenSSL, libb2, Brotli, D-Bus, double-conversion, FreeType, GLib, Graphite2, HarfBuzz, ICU, gettext, md4c, PCRE2, libpng, and zstd | Project `LICENSE` | Notices and license texts for the bundled frameworks and libraries are missing. Some archive entries are versioned links to the same library; the list groups them by component. |
| Ubuntu 26.04 DEB | The app executable; Qt, OpenSSL, Argon2, and other libraries are system package dependencies | Project `LICENSE` under `/usr/share/doc/codec_cipher` | The preview lacked `/usr/share/doc/project-codec-cipher/copyright`. A source-controlled file and package check have been added; the new artifact must pass CI before this row can be marked fixed. |

The [Qt 6.8 licensing page](https://doc.qt.io/qt-6.8/licensing.html) and [Qt third-party component inventory](https://doc.qt.io/qt-6.8/licenses-used-in-qt.html) are starting points for the Qt binaries. The corresponding notices must match the version and components actually shipped. [OpenSSL 3 uses Apache-2.0](https://www.openssl-library.org/source/license/); the [Argon2 reference source](https://github.com/P-H-C/phc-winner-argon2) is dual licensed under CC0 or Apache-2.0. [Debian Policy section 12.5](https://www.debian.org/doc/debian-policy/ch-docs.html#copyright-information) specifies the package-specific `copyright` location and contents.

Before release, collect full notices from the exact Qt SDK and Homebrew bottles used for the binaries, identify bundled Qt third-party code, include the required texts in each archive, and make package inspection fail when a required notice is absent. A component list or hyperlink alone is not a substitute for the applicable license text.

## Windows notice work in progress

The next Windows preview includes the 37 license texts from the verified Qt Base 6.8.3 source archive and `qtbase-6.8.3.spdx.json` from the same-version binary SDK used in CI. The clean-runner package check requires the LGPL and GPL texts, the SBOM, and their provenance note. This is a version-matched starting point for reviewing embedded third-party attributions; it does not close the release notice gate until the exact shipped component obligations have been checked.

## macOS notice work in progress

The macOS CI build is moving from a changing Homebrew Qt formula to the same pinned Qt Base 6.8.3 SDK. Its next package check requires the matching license texts and binary SBOM. Homebrew Argon2, OpenSSL, and any libraries collected transitively into the `.app` still need exact-version notice review and package coverage.
