# Development Guide

Codec Cipher is a CMake-based C++ project. The file-encryption prototype uses Windows CNG on Windows, OpenSSL Crypto on macOS and Linux, and Argon2 on all platforms. The optional desktop target uses Qt 6 Widgets and Concurrent. Distributions will need to satisfy Qt's applicable license and dependency-notice requirements. See the [desktop product roadmap](product_roadmap.md) for the remaining release gates.

## Local Build Commands

From the repository root, after installing Argon2 development files (and OpenSSL on macOS/Linux):

```bash
cmake -S . -B build
cmake --build build
```

Run the application after a successful build:

```bash
./build/codec_cipher
```

For multi-configuration generators such as Visual Studio, build a specific configuration and run the matching executable location:

```powershell
cmake -S . -B build "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_INSTALLATION_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Debug
.\build\Debug\codec_cipher.exe
```

## Clean Build Commands

Remove generated build output and configure again:

```bash
rm -rf build
cmake -S . -B build
cmake --build build
```

On Windows PowerShell:

```powershell
Remove-Item -Recurse -Force build
cmake -S . -B build
cmake --build build --config Debug
```

## Expected CMake Workflow

1. Configure with `cmake -S . -B build`.
2. Build with `cmake --build build`.
3. Run the executable from the generated build directory.
4. Keep generated build files out of version control.
5. Update `CMakeLists.txt` when adding new source files.

The desktop target deliberately uses Qt; the file core uses Windows CNG or OpenSSL plus Argon2. Keep these dependencies pinned and documented.

With a desktop build configured, run the automated UI round trip, launch smoke test, and installed-app file self-test with `ctest --test-dir build-desktop -C Release -R '^desktop_' --output-on-failure`. The UI test drives the actual Qt window under the platform plugin selected by CTest. `codec_cipher_desktop --self-test` creates a multi-record binary file in a temporary directory, checks exact v2 recovery with a Unicode password, and requires a changed authentication tag to fail without plaintext output. It is also available on a downloaded package for local diagnostics.

## File-format fuzzing

On Linux with Clang, OpenSSL, and Argon2 development packages installed, run the shared framing parser under libFuzzer and the address and undefined-behavior sanitizers:

```bash
cmake -S . -B build-fuzz -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=clang++ -DCODEC_CIPHER_BUILD_FUZZER=ON -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-fuzz --target file_format_fuzzer --parallel 2
mkdir -p build-fuzz/corpus
cp tests/fixtures/v1_sample.ccf tests/fixtures/v2_sample.ccf build-fuzz/corpus/
build-fuzz/file_format_fuzzer -max_total_time=60 -max_len=4096 build-fuzz/corpus
```

This target exercises the production header and record-length checks without running the password KDF for each mutation. A second target sends mutated v1 and v2 files through the complete decryption path, including PBKDF2 or Argon2id, AES-GCM, and temporary-output handling:

```bash
cmake --build build-fuzz --target file_decrypt_fuzzer --parallel 2
mkdir -p build-fuzz/decrypt-corpus
cp tests/fixtures/v1_sample.ccf tests/fixtures/v2_sample.ccf build-fuzz/decrypt-corpus/
build-fuzz/file_decrypt_fuzzer -max_total_time=120 -print_final_stats=1 -max_len=4096 build-fuzz/decrypt-corpus
```

The decryption target selects the public password matching each fixed v1 or v2 fixture. It checks that rejected inputs leave no output or temporary file. CI allocates 60 seconds to framing mutations and 120 seconds to full decryption, then retains the mutated corpora and any crash input for seven days. These runs are still short and do not simulate low memory, process crashes, or hostile filesystem races. Preserve and investigate any crash artifacts before changing the code.

Run `python tools/make_v1_fixture.py --check` and `python tools/make_v2_fixture.py --check` to reproduce both fixed compatibility files with Python rather than the C++ writer. `tools/ci_interop.py` performs both comparisons in CI before checking decryption and a fresh C++ v2 output.

## Desktop preview packages

Build the optional desktop target in Release mode, then run `cpack --config build-desktop/CPackConfig.cmake -C Release -B build-desktop/packages`. On Windows this creates a ZIP containing the executable, runtime DLLs, Qt's Windows platform plugin, available dependency notices from vcpkg, and, for the pinned Qt 6.8.3 SDK, matching license texts and its binary SBOM. The Linux CI build produces a `.deb` for Ubuntu 26.04 whose system library dependencies are derived by `dpkg-shlibdeps`, plus a TGZ preview. The macOS CI build uses the same pinned Qt 6.8.3 SDK on macOS 15 with Xcode 16.4 because that Qt release links Apple's AGL framework, which is absent from the macOS 26 SDK. It produces a `.app` bundle in a TGZ with its linked Qt, Argon2, OpenSSL, and other Homebrew libraries plus the required platform plugins. Each preview package has a SHA-256 manifest and a separate-runner packaged-app file self-test. On branch pushes, CI also creates a [GitHub artifact attestation](https://docs.github.com/en/actions/how-tos/secure-your-work/use-artifact-attestations/use-artifact-attestations) for each package and verifies its repository, workflow, source commit, and branch on the clean runner. These are experimental previews; Windows signing, macOS signing and notarization, independent license review, interactive clean-system testing, and the release gates in [product_roadmap.md](product_roadmap.md) remain open. See the [package notice audit](package_notice_audit.md) for the remaining bundled-library notices.

For a downloaded preview package from a known `main` commit, compare its accompanying `SHA256SUMS`, then verify its provenance with `gh attestation verify <package> -R superflyad/codec_cipher --signer-workflow superflyad/codec_cipher/.github/workflows/ci.yml --source-ref refs/heads/main --source-digest <full-commit-sha>`. The attestation binds the package bytes to a build identity; it does not certify the program's security or replace platform signing. The fresh Ubuntu runner also purges the installed DEB and checks that its executable is removed.

## Direct main promotion

Before a direct push to `main`, run relevant local tests, then push the exact commit to `task/preflight` without opening a pull request. CI runs the full Windows, macOS, and Ubuntu builds and tests, sanitizer and fuzz tests, a CodeQL C++ analysis with a manual build, desktop interactions, and clean-runner package checks on that branch. Once all eleven jobs pass, run `pwsh tools/promote-main.ps1` from a clean local `main` branch. The script checks that the preflight branch and successful CI run match `HEAD`, verifies each required job, confirms that `main` can fast-forward, and then pushes that commit to `main`. GitHub Actions runs again on `main` after the push. A passing CodeQL job proves analysis completed; review its alerts separately before a release.

## Directory Responsibilities

- `app/` contains the application entry point and command-line interaction wiring.
- `include/` contains project headers and class declarations.
- `src/` contains class implementations.
- `docs/` contains design notes, development guidance, and planning documents.
- `saves/` is the local persistence directory for generated object save files. The directory is preserved with `.gitkeep`, but generated saves are ignored.

## Adding a New Class Cleanly

1. Choose a focused class name that describes one responsibility.
2. Add the class declaration to `include/<ClassName>.h`.
3. Add the implementation to `src/<ClassName>.cpp`.
4. Include only the headers the class needs.
5. Prefer standard library types and algorithms before introducing new abstractions.
6. Add the new `.cpp` file to the executable source list in `CMakeLists.txt`.
7. Keep persistence, terminal UI, and object-model concerns separated when possible.
8. Build with CMake before submitting the change.
