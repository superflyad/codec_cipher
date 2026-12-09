#include "DimensionalTransform.h"
#include "FileCipher.h"
#include "FileCipherFormat.h"
#include <argon2.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <fcntl.h>
#include <sys/resource.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <sys/clonefile.h>
#include <sys/stat.h>
#endif

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#endif

namespace fs = std::filesystem;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "Could not read test file");
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {});
}

void writeFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    require(bool(out), "Could not create test file");
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    require(bool(out), "Could not write test file");
}

#if defined(__APPLE__) || defined(__linux__)
void requireWriteLimitCleanup(const fs::path& plain, const fs::path& sealed,
                              const fs::path& directory, const std::string& password) {
    for (const bool encrypt : {true, false}) {
        const std::string name = encrypt ? "write-limit.ccf" : "write-limit.bin";
        const fs::path output = directory / name;
        const pid_t child = ::fork();
        require(child >= 0, "Could not start write-limit test process");
        if (child == 0) {
            if (::signal(SIGXFSZ, SIG_IGN) == SIG_ERR) ::_exit(91);
            struct rlimit limit{};
            limit.rlim_cur = 256 * 1024;
            limit.rlim_max = 256 * 1024;
            if (::setrlimit(RLIMIT_FSIZE, &limit) != 0) ::_exit(92);
            try {
                if (encrypt) codec_cipher::encryptFile(plain, output, password);
                else codec_cipher::decryptFile(sealed, output, password);
            } catch (const std::system_error& error) {
                ::_exit(error.code().value() == EFBIG ? 88 : 89);
            } catch (const std::exception&) {
                ::_exit(89);
            }
            ::_exit(90);
        }
        int status = 0;
        require(::waitpid(child, &status, 0) == child &&
                WIFEXITED(status) && WEXITSTATUS(status) == 88,
                "Output did not report the injected file-size write failure");
        require(!fs::exists(output), "Write failure published a partial output");
        for (const auto& entry : fs::directory_iterator(directory)) {
            require(entry.path().filename().string().rfind(name + ".tmp.", 0) != 0,
                    "Write failure left a named temporary output");
        }
    }
}
#endif

#ifdef __APPLE__
bool macUnlinkedCloneSupported(const fs::path& directory) {
    const fs::path source = directory / "unlinked-clone-source";
    const fs::path destination = directory / "unlinked-clone-destination";
    const int fd = ::open(source.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
    require(fd >= 0, "Could not open macOS clone probe source");
    const std::array<char, 7> bytes{'c', 'l', 'o', 'n', 'e', 0, 'x'};
    require(::write(fd, bytes.data(), bytes.size()) == bytes.size() &&
            ::fsync(fd) == 0 && ::unlink(source.c_str()) == 0,
            "Could not prepare unlinked macOS clone source");
    const int result = ::fclonefileat(fd, AT_FDCWD, destination.c_str(), 0);
    const int cloneError = errno;
    ::close(fd);
    if (result != 0) {
        if (cloneError == ENOTSUP || cloneError == ENOSYS) return false;
        throw std::runtime_error("macOS could not clone an unlinked source, errno " +
                                 std::to_string(cloneError));
    }
    require(readFile(destination) == std::vector<std::uint8_t>(bytes.begin(), bytes.end()),
            "macOS unlinked clone changed file bytes");
    fs::remove(destination);
    return true;
}
#endif

#ifdef _WIN32
void requirePrivateWindowsAcl(const fs::path& path) {
    HANDLE token = nullptr;
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) != 0,
            "Could not inspect current Windows user");
    DWORD tokenSize = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &tokenSize);
    std::vector<std::uint64_t> tokenData((tokenSize + 7) / 8);
    const BOOL gotUser = GetTokenInformation(token, TokenUser, tokenData.data(),
                                             tokenSize, &tokenSize);
    CloseHandle(token);
    require(gotUser != 0, "Could not read current Windows user");
    const PSID user = reinterpret_cast<TOKEN_USER*>(tokenData.data())->User.Sid;

    HANDLE file = CreateFileW(path.c_str(), READ_CONTROL,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(file != INVALID_HANDLE_VALUE, "Could not inspect output permissions");
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD result = GetSecurityInfo(file, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                         nullptr, nullptr, &acl, nullptr, &descriptor);
    CloseHandle(file);
    require(result == ERROR_SUCCESS, "Could not read output permissions");
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision = 0;
    void* ace = nullptr;
    const bool privateAcl = GetSecurityDescriptorControl(descriptor, &control, &revision) &&
                            (control & SE_DACL_PROTECTED) && acl && acl->AceCount == 1 &&
                            GetAce(acl, 0, &ace) &&
                            static_cast<ACE_HEADER*>(ace)->AceType == ACCESS_ALLOWED_ACE_TYPE &&
                            EqualSid(&static_cast<ACCESS_ALLOWED_ACE*>(ace)->SidStart, user);
    LocalFree(descriptor);
    require(privateAcl, "Windows output ACL grants access beyond the current user");
}

void requireWindowsCrashCleanup(const fs::path& sealed, const fs::path& directory) {
    const fs::path output = directory / "crash-recovered.bin";
    std::array<wchar_t, 32768> executable{};
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
                                            static_cast<DWORD>(executable.size()));
    require(length > 0 && length < executable.size(), "Could not locate crash-test executable");
    std::wstring command = L"\"" + std::wstring(executable.data(), length) +
                           L"\" --crash-decrypt \"" + sealed.wstring() +
                           L"\" \"" + output.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    require(CreateProcessW(executable.data(), command.data(), nullptr, nullptr,
                           FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                           &startup, &process) != 0,
            "Could not launch crash-test process");
    const DWORD wait = WaitForSingleObject(process.hProcess, 30000);
    if (wait != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 91);
    DWORD exitCode = 0;
    const BOOL gotExitCode = GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    require(wait == WAIT_OBJECT_0 && gotExitCode && exitCode == 88,
            "Crash test did not reach the plaintext write pass");
    require(!fs::exists(output), "Abrupt decryption exit published partial plaintext");
    for (const auto& entry : fs::directory_iterator(directory)) {
        require(entry.path().filename().string().rfind("crash-recovered.bin.tmp.", 0) != 0,
                "Abrupt decryption exit left a named plaintext file");
    }
}
#endif

template<class Action>
void expectRejected(Action action, const fs::path& output) {
    bool rejected = false;
    try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "Invalid input was accepted");
    require(!fs::exists(output), "A rejected file left an output behind");
}

template<class Action>
void expectCancelled(Action action, const fs::path& output) {
    bool cancelled = false;
    try { action(); }
    catch (const std::exception& error) {
        cancelled = std::string(error.what()) == "Operation cancelled";
    }
    require(cancelled, "Operation did not report cancellation");
    require(!fs::exists(output), "Cancelled operation left an output behind");
}

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
    if (argc == 4 && std::wstring(argv[1]) == L"--crash-decrypt") {
        codec_cipher::FileOperationOptions options;
        options.progress = [](std::uint64_t done, std::uint64_t total) {
            if (done > total / 2 && done < total) {
                TerminateProcess(GetCurrentProcess(), 88);
            }
        };
        try {
            codec_cipher::decryptFile(fs::path(argv[2]), fs::path(argv[3]),
                                      "correct horse battery staple example", options);
        } catch (const std::exception&) { return 89; }
        return 90;
    }
#else
int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
#endif
    try {
        const std::array<std::uint8_t, 4> finalLength{};
        const auto finalShape = codec_cipher::format::parseRecordLength(
            finalLength.data(), finalLength.size(), std::numeric_limits<std::uint32_t>::max());
        require(finalShape.final && finalShape.paddedLength == 0,
                "Final record at the last counter was rejected");
        const std::array<std::uint8_t, 4> nonFinalLength{1, 0, 0, 0};
        bool exhaustedCounterRejected = false;
        try {
            codec_cipher::format::parseRecordLength(
                nonFinalLength.data(), nonFinalLength.size(), std::numeric_limits<std::uint32_t>::max());
        } catch (const std::exception&) { exhaustedCounterRejected = true; }
        require(exhaustedCounterRejected, "Non-final record reused the final counter");
        const std::string generatedPassword = codec_cipher::generatePassword();
        require(generatedPassword.size() == 64 &&
                generatedPassword.find_first_not_of("0123456789abcdef") == std::string::npos,
                "Generated password has the wrong encoding");
        require(generatedPassword != codec_cipher::generatePassword(),
                "The random generator repeated a 256-bit password");
        // RFC 9106 section 5.3, Argon2id version 1.3 known-answer vector.
        std::array<std::uint8_t, 32> argonOutput{};
        std::array<std::uint8_t, 32> argonPassword{};
        std::array<std::uint8_t, 16> argonSalt{};
        std::array<std::uint8_t, 8> argonSecret{};
        std::array<std::uint8_t, 12> argonAd{};
        argonPassword.fill(1);
        argonSalt.fill(2);
        argonSecret.fill(3);
        argonAd.fill(4);
        argon2_context argonContext{};
        argonContext.out = argonOutput.data();
        argonContext.outlen = static_cast<std::uint32_t>(argonOutput.size());
        argonContext.pwd = argonPassword.data();
        argonContext.pwdlen = static_cast<std::uint32_t>(argonPassword.size());
        argonContext.salt = argonSalt.data();
        argonContext.saltlen = static_cast<std::uint32_t>(argonSalt.size());
        argonContext.secret = argonSecret.data();
        argonContext.secretlen = static_cast<std::uint32_t>(argonSecret.size());
        argonContext.ad = argonAd.data();
        argonContext.adlen = static_cast<std::uint32_t>(argonAd.size());
        argonContext.t_cost = 3;
        argonContext.m_cost = 32;
        argonContext.lanes = 4;
        argonContext.threads = 4;
        argonContext.version = ARGON2_VERSION_13;
        require(argon2_ctx(&argonContext, Argon2_id) == ARGON2_OK,
                "Argon2id RFC vector could not run");
        const std::array<std::uint8_t, 32> argonExpected = {
            0x0d, 0x64, 0x0d, 0xf5, 0x8d, 0x78, 0x76, 0x6c,
            0x08, 0xc0, 0x37, 0xa3, 0x4a, 0x8b, 0x53, 0xc9,
            0xd0, 0x1e, 0xf0, 0x45, 0x2d, 0x75, 0xb6, 0x5e,
            0xb5, 0x25, 0x20, 0xe9, 0x6b, 0x01, 0xe6, 0x59
        };
        require(argonOutput == argonExpected, "Argon2id RFC vector mismatch");
        for (unsigned pattern = 0; pattern < 256; ++pattern) {
            std::array<std::uint8_t, 16> block{};
            for (unsigned i = 0; i < 16; ++i) block[i] = static_cast<std::uint8_t>(pattern + i * 37);
            const auto original = block;
            codec_cipher::transform4D(block.data());
            codec_cipher::inverseTransform4D(block.data());
            require(block == original, "4D transform failed to invert");
        }
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const fs::path directory = fs::temp_directory_path() /
                                   ("codec_cipher_test_" + std::to_string(stamp));
        fs::create_directory(directory);
        try {
#ifdef __APPLE__
            const bool anonymousMacSupported = macUnlinkedCloneSupported(directory);
            require(std::getenv("CODEC_REQUIRE_ANONYMOUS_TEMP") == nullptr ||
                    anonymousMacSupported,
                    "CI runner does not support the required macOS unlinked clone test");
#endif
            const fs::path fixtureRoot = fs::path(CODEC_CIPHER_SOURCE_DIR) / "tests" / "fixtures";
            const fs::path fixtureOutput = directory / "v1-recovered.bin";
            codec_cipher::decryptFile(fixtureRoot / "v1_sample.ccf", fixtureOutput,
                                      "demo passphrase 2026");
            require(readFile(fixtureOutput) == readFile(fixtureRoot / "v1_sample.bin"),
                    "Existing v1 fixture did not recover exactly");
            fs::remove(fixtureOutput);
            const fs::path v2FixtureOutput = directory / "v2-recovered.bin";
            codec_cipher::decryptFile(fixtureRoot / "v2_sample.ccf", v2FixtureOutput,
                                      u8"m\u00E9moire \u6C34 2026");
            require(readFile(v2FixtureOutput) == readFile(fixtureRoot / "v1_sample.bin"),
                    "Independent v2 fixture did not recover exactly");
#ifdef __APPLE__
            struct stat macOutputStatus{};
            require(::stat(v2FixtureOutput.c_str(), &macOutputStatus) == 0 &&
                    (macOutputStatus.st_mode & 0777) == 0600,
                    "macOS recovered output has unexpected permissions");
#endif
            fs::remove(v2FixtureOutput);
            const std::string password = "correct horse battery staple example";
            constexpr std::size_t v2HeaderSize = 52;
            const fs::path unicodePlain = directory / fs::u8path(u8"file-\u00E9.bin");
            const fs::path unicodeSealed = directory / fs::u8path(u8"file-\u00E9.ccf");
            const fs::path unicodeRecovered = directory / fs::u8path(u8"file-\u00E9.recovered");
            const std::vector<std::uint8_t> unicodeBytes = {0, 1, 2, 0, 255, 128, 42};
            writeFile(unicodePlain, unicodeBytes);
            const std::string unicodePassword = u8"m\u00E9moire \u6C34 2026";
            codec_cipher::encryptFile(unicodePlain, unicodeSealed, unicodePassword);
            codec_cipher::decryptFile(unicodeSealed, unicodeRecovered, unicodePassword);
            require(readFile(unicodeRecovered) == unicodeBytes,
                    "Unicode password or filename did not recover exactly");
            const fs::path legacySealed = directory / "legacy.ccf";
            const fs::path legacyRecovered = directory / "legacy.recovered";
            codec_cipher::FileOperationOptions legacyOptions;
            legacyOptions.formatVersion = 1;
            codec_cipher::encryptFile(unicodePlain, legacySealed, password, legacyOptions);
            codec_cipher::decryptFile(legacySealed, legacyRecovered, password);
            require(readFile(legacyRecovered) == unicodeBytes,
                    "New v1 file did not recover exactly");
            const fs::path invalidPasswordOutput = directory / "invalid-password.ccf";
            expectRejected([&] {
                codec_cipher::encryptFile(unicodePlain, invalidPasswordOutput,
                                          std::string(1, static_cast<char>(0xff)));
            }, invalidPasswordOutput);
            expectRejected([&] {
                codec_cipher::decryptFile(unicodeSealed, invalidPasswordOutput,
                                          std::string(1, static_cast<char>(0xff)));
            }, invalidPasswordOutput);
            for (const std::size_t size : {std::size_t(0), std::size_t(17),
                                           std::size_t(1024 * 1024 + 31)}) {
                const fs::path plain = directory / "plain.bin";
                const fs::path sealed = directory / "sealed.ccf";
                const fs::path recovered = directory / "recovered.bin";
                std::vector<std::uint8_t> bytes(size);
                for (std::size_t i = 0; i < size; ++i) {
                    bytes[i] = static_cast<std::uint8_t>((i * 131 + i / 19) & 255);
                }
                writeFile(plain, bytes);
                codec_cipher::encryptFile(plain, sealed, password);
                require(readFile(sealed) != bytes, "Encryption did not change the file");
                const auto formatBytes = readFile(sealed);
                require(formatBytes.size() >= v2HeaderSize + 20 &&
                        std::equal(formatBytes.begin(), formatBytes.begin() + 8,
                                   "CCFILE2\0"), "Default writer did not use v2");
                codec_cipher::decryptFile(sealed, recovered, password);
                require(readFile(recovered) == bytes, "File did not recover exactly");
#ifdef _WIN32
                if (size == 17) {
                    const fs::path previousDirectory = fs::current_path();
                    const fs::path relativeOutput = fs::path("  relative recovered.bin");
                    fs::current_path(directory);
                    try {
                        codec_cipher::decryptFile(sealed, relativeOutput, password);
                        require(readFile(relativeOutput) == bytes,
                                "Relative Windows output did not recover exactly");
                        fs::remove(relativeOutput);
                    } catch (...) {
                        fs::current_path(previousDirectory);
                        throw;
                    }
                    fs::current_path(previousDirectory);
                }
                requirePrivateWindowsAcl(sealed);
                requirePrivateWindowsAcl(recovered);
#endif
#ifndef _WIN32
                const auto unsafePermissions = fs::perms::group_all | fs::perms::others_all;
                require((fs::status(sealed).permissions() & unsafePermissions) == fs::perms::none,
                        "Encrypted output has broad permissions");
                require((fs::status(recovered).permissions() & unsafePermissions) == fs::perms::none,
                        "Decrypted output has broad permissions");
#endif

                if (size > 1024 * 1024) {
#if defined(__APPLE__) || defined(__linux__)
                    requireWriteLimitCleanup(plain, sealed, directory, password);
#endif
                    const fs::path rejected = directory / "rejected.bin";
                    const fs::path cancelledSealed = directory / "cancelled.ccf";
                    std::atomic_bool cancelEncrypt{false};
                    codec_cipher::FileOperationOptions encryptOptions;
                    encryptOptions.cancel = &cancelEncrypt;
                    encryptOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        require(done <= total, "Encryption progress exceeded input size");
                        if (done > 0) cancelEncrypt.store(true);
                    };
                    expectCancelled([&] {
                        codec_cipher::encryptFile(plain, cancelledSealed, password, encryptOptions);
                    }, cancelledSealed);
                    std::atomic_bool cancelDecrypt{false};
                    codec_cipher::FileOperationOptions decryptOptions;
                    decryptOptions.cancel = &cancelDecrypt;
                    decryptOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        require(done <= total, "Decryption progress exceeded input size");
                        if (done > v2HeaderSize) cancelDecrypt.store(true);
                    };
                    expectCancelled([&] {
                        codec_cipher::decryptFile(sealed, rejected, password, decryptOptions);
                    }, rejected);
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        const auto name = entry.path().filename().string();
                        require(name.rfind("cancelled.ccf.tmp.", 0) != 0 &&
                                name.rfind("rejected.bin.tmp.", 0) != 0,
                                "Cancellation left a temporary file");
                    }
                    expectRejected([&] { codec_cipher::decryptFile(sealed, rejected, "wrong password"); }, rejected);
                    auto encrypted = readFile(sealed);
                    auto oversized = encrypted;
                    std::fill(oversized.begin() + v2HeaderSize,
                              oversized.begin() + v2HeaderSize + 4, 0xff);
                    const fs::path oversizedRecord = directory / "oversized.ccf";
                    writeFile(oversizedRecord, oversized);
                    expectRejected([&] {
                        codec_cipher::decryptFile(oversizedRecord, rejected, password);
                    }, rejected);
                    constexpr std::size_t firstRecord = 4 + 1024 * 1024 + 16;
                    constexpr std::size_t secondRecord = 4 + 32 + 16;
                    const std::size_t secondStart = v2HeaderSize + firstRecord;
                    std::vector<std::uint8_t> reordered;
                    reordered.insert(reordered.end(), encrypted.begin(),
                                     encrypted.begin() + v2HeaderSize);
                    reordered.insert(reordered.end(), encrypted.begin() + secondStart,
                                     encrypted.begin() + secondStart + secondRecord);
                    reordered.insert(reordered.end(), encrypted.begin() + v2HeaderSize,
                                     encrypted.begin() + secondStart);
                    reordered.insert(reordered.end(), encrypted.begin() + secondStart + secondRecord,
                                     encrypted.end());
                    const fs::path reorderedFile = directory / "reordered.ccf";
                    writeFile(reorderedFile, reordered);
                    expectRejected([&] {
                        codec_cipher::decryptFile(reorderedFile, rejected, password);
                    }, rejected);
                    encrypted[v2HeaderSize + 4] ^= 0x80; // first ciphertext byte
                    const fs::path tampered = directory / "tampered.ccf";
                    writeFile(tampered, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(tampered, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.resize(encrypted.size() - 20); // drop final length and tag
                    const fs::path truncated = directory / "truncated.ccf";
                    writeFile(truncated, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(truncated, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.back() ^= 1; // final authentication tag
                    const fs::path badFinal = directory / "bad-final.ccf";
                    writeFile(badFinal, encrypted);
                    bool sawPreflightData = false;
                    codec_cipher::FileOperationOptions preflightOptions;
                    preflightOptions.progress = [&](std::uint64_t done, std::uint64_t) {
                        if (done > 0) sawPreflightData = true;
                        for (const auto& entry : fs::directory_iterator(directory)) {
                            require(entry.path().filename().string().rfind("rejected.bin.tmp.", 0) != 0,
                                    "Unverified file created a plaintext temporary output");
                        }
                    };
                    expectRejected([&] {
                        codec_cipher::decryptFile(badFinal, rejected, password, preflightOptions);
                    }, rejected);
                    require(sawPreflightData, "Tampered final tag skipped the preflight records");
                    bool interruptedAfterPlaintextWrite = false;
                    codec_cipher::FileOperationOptions writeFailureOptions;
                    writeFailureOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        if (done > total / 2 && done < total) {
                            interruptedAfterPlaintextWrite = true;
                            throw std::runtime_error("Injected failure after plaintext write");
                        }
                    };
                    expectRejected([&] {
                        codec_cipher::decryptFile(sealed, rejected, password, writeFailureOptions);
                    }, rejected);
                    require(interruptedAfterPlaintextWrite,
                            "Injected failure did not reach the plaintext write pass");
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        require(entry.path().filename().string().rfind("rejected.bin.tmp.", 0) != 0,
                                "Failed decryption left a plaintext temporary file");
                    }
                    // The first pass is only a snapshot of the bytes seen at
                    // that time. Change the final tag after it succeeds and
                    // require the write pass to authenticate again.
                    const fs::path changedBetweenPasses = directory / "changed-between-passes.ccf";
                    writeFile(changedBetweenPasses, readFile(sealed));
                    const char changedFinalTagByte = static_cast<char>(encrypted.back());
                    bool changedAfterPreflight = false;
                    bool wroteBeforeChangedTag = false;
                    codec_cipher::FileOperationOptions changedInputOptions;
                    changedInputOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        if (done == total / 2 && !changedAfterPreflight) {
                            std::fstream changed(changedBetweenPasses,
                                                 std::ios::binary | std::ios::in | std::ios::out);
                            require(bool(changed), "Could not open preflight input for mutation");
                            changed.seekp(-1, std::ios::end);
                            changed.put(changedFinalTagByte);
                            changed.flush();
                            require(bool(changed), "Could not mutate input after preflight");
                            changedAfterPreflight = true;
                        }
                        if (done > total / 2 && done < total) wroteBeforeChangedTag = true;
                    };
                    expectRejected([&] {
                        codec_cipher::decryptFile(changedBetweenPasses, rejected,
                                                   password, changedInputOptions);
                    }, rejected);
                    require(changedAfterPreflight,
                            "Input mutation did not occur between decryption passes");
                    require(wroteBeforeChangedTag,
                            "Changed final tag did not reach the plaintext write pass");
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        require(entry.path().filename().string().rfind("rejected.bin.tmp.", 0) != 0,
                                "Changed input left a plaintext temporary file");
                    }
#if defined(__linux__) || defined(__APPLE__)
                    // Simulate an abrupt exit after the first plaintext record
                    // on volumes that support unnamed decryption staging.
#ifdef __linux__
                    const int probe = ::open(directory.c_str(), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
                    const bool anonymousSupported = probe >= 0 &&
                        fs::is_directory("/proc/self/fd");
                    if (probe >= 0) ::close(probe);
#else
                    const bool anonymousSupported = anonymousMacSupported;
#endif
                    require(std::getenv("CODEC_REQUIRE_ANONYMOUS_TEMP") == nullptr ||
                            anonymousSupported,
                            "CI runner does not support the required unnamed-temp crash test");
                    if (anonymousSupported) {
                        const fs::path crashOutput = directory / "crash-recovered.bin";
                        const pid_t child = ::fork();
                        require(child >= 0, "Could not start crash recovery test");
                        if (child == 0) {
                            codec_cipher::FileOperationOptions crashOptions;
                            crashOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                                if (done > total / 2 && done < total) {
                                    for (const auto& entry : fs::directory_iterator(directory)) {
                                        if (entry.path().filename().string().rfind(
                                                "crash-recovered.bin.tmp.", 0) == 0) {
                                            ::_exit(87);
                                        }
                                    }
                                    ::_exit(88);
                                }
                            };
                            try { codec_cipher::decryptFile(sealed, crashOutput, password, crashOptions); }
                            catch (const std::exception&) { ::_exit(89); }
                            ::_exit(90);
                        }
                        int status = 0;
                        require(::waitpid(child, &status, 0) == child &&
                                WIFEXITED(status) && WEXITSTATUS(status) == 88,
                                "Crash test did not reach an unnamed plaintext output");
                        require(!fs::exists(crashOutput),
                                "Abrupt decryption exit published partial plaintext");
                        for (const auto& entry : fs::directory_iterator(directory)) {
                            require(entry.path().filename().string().rfind(
                                    "crash-recovered.bin.tmp.", 0) != 0,
                                    "Abrupt decryption exit left a named plaintext file");
                        }
                    }
#endif
#ifdef _WIN32
                    requireWindowsCrashCleanup(sealed, directory);
#endif
                    encrypted = readFile(sealed);
                    encrypted[20] ^= 1; // salt is part of the authenticated header
                    const fs::path badHeader = directory / "bad-header.ccf";
                    writeFile(badHeader, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(badHeader, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted[44] ^= 1; // unsupported Argon2 memory cost, rejected before KDF
                    const fs::path badCost = directory / "bad-cost.ccf";
                    writeFile(badCost, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(badCost, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.push_back(0);
                    const fs::path extended = directory / "extended.ccf";
                    writeFile(extended, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(extended, rejected, password); }, rejected);
                    bool existingOutputRejected = false;
                    try { codec_cipher::decryptFile(sealed, recovered, password); }
                    catch (const std::exception&) { existingOutputRejected = true; }
                    require(existingOutputRejected, "Existing output was overwritten");
                    require(readFile(recovered) == bytes, "Existing output was changed");
                    const std::vector<std::uint8_t> raceSentinel{0x43, 0x43, 0x46, 0};
                    const fs::path racedSealed = directory / "raced.ccf";
                    bool racedEncryptCreated = false;
                    codec_cipher::FileOperationOptions racedEncryptOptions;
                    racedEncryptOptions.progress = [&](std::uint64_t done, std::uint64_t) {
                        if (done > 0 && !racedEncryptCreated) {
                            writeFile(racedSealed, raceSentinel);
                            racedEncryptCreated = true;
                        }
                    };
                    bool racedEncryptRejected = false;
                    try { codec_cipher::encryptFile(plain, racedSealed, password, racedEncryptOptions); }
                    catch (const std::exception&) { racedEncryptRejected = true; }
                    require(racedEncryptCreated && racedEncryptRejected &&
                            readFile(racedSealed) == raceSentinel,
                            "Encryption replaced a destination created during processing");
                    const fs::path racedRecovered = directory / "raced-recovered.bin";
                    bool racedDecryptCreated = false;
                    codec_cipher::FileOperationOptions racedDecryptOptions;
                    racedDecryptOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        if (done > total / 2 && !racedDecryptCreated) {
                            writeFile(racedRecovered, raceSentinel);
                            racedDecryptCreated = true;
                        }
                    };
                    bool racedDecryptRejected = false;
                    try { codec_cipher::decryptFile(sealed, racedRecovered, password, racedDecryptOptions); }
                    catch (const std::exception&) { racedDecryptRejected = true; }
                    require(racedDecryptCreated && racedDecryptRejected &&
                            readFile(racedRecovered) == raceSentinel,
                            "Decryption replaced a destination created during processing");
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        const auto name = entry.path().filename().string();
                        require(name.rfind("raced.ccf.tmp.", 0) != 0 &&
                                name.rfind("raced-recovered.bin.tmp.", 0) != 0,
                                "Destination race left a temporary file");
                    }
                    fs::remove(racedSealed);
                    fs::remove(racedRecovered);
#ifndef _WIN32
                    const fs::path dangling = directory / "dangling-output";
                    const fs::path missingTarget = directory / "missing-target";
                    fs::create_symlink(missingTarget, dangling);
                    bool symlinkRejected = false;
                    try { codec_cipher::encryptFile(plain, dangling, password); }
                    catch (const std::exception&) { symlinkRejected = true; }
                    require(symlinkRejected, "Dangling output symlink was accepted");
                    symlinkRejected = false;
                    try { codec_cipher::decryptFile(sealed, dangling, password); }
                    catch (const std::exception&) { symlinkRejected = true; }
                    require(symlinkRejected, "Decryption accepted a dangling output symlink");
                    require(!fs::exists(missingTarget),
                            "Cipher operation followed a dangling output symlink");
                    fs::remove(dangling);
                    const fs::path racedLink = directory / "raced-link-output";
                    bool linkCreated = false;
                    codec_cipher::FileOperationOptions linkRaceOptions;
                    linkRaceOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        if (done > total / 2 && !linkCreated) {
                            fs::create_symlink(missingTarget, racedLink);
                            linkCreated = true;
                        }
                    };
                    symlinkRejected = false;
                    std::string linkError;
                    try { codec_cipher::decryptFile(sealed, racedLink, password, linkRaceOptions); }
                    catch (const std::exception& error) {
                        symlinkRejected = true;
                        linkError = error.what();
                    }
                    const bool linkStillPresent = fs::is_symlink(fs::symlink_status(racedLink));
                    const bool linkTargetCreated = fs::exists(missingTarget);
                    if (!linkCreated || !symlinkRejected || !linkStillPresent || linkTargetCreated) {
                        std::cerr << "Symlink race diagnostics: created=" << linkCreated
                                  << " rejected=" << symlinkRejected
                                  << " symlink=" << linkStillPresent
                                  << " target=" << linkTargetCreated
                                  << " error=" << linkError << '\n';
                    }
                    require(linkCreated && symlinkRejected && linkStillPresent &&
                            !linkTargetCreated,
                            "Decryption followed or replaced a symlink created during processing");
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        require(entry.path().filename().string().rfind(
                                    "raced-link-output.tmp.", 0) != 0,
                                "Rejected symlink race left a temporary file");
                    }
                    fs::remove(racedLink);
#endif
                }
                fs::remove(plain);
                fs::remove(sealed);
                fs::remove(recovered);
            }
        } catch (...) {
            fs::remove_all(directory);
            throw;
        }
        fs::remove_all(directory);
        std::cout << "File cipher tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "File cipher test failed: " << error.what() << '\n';
        return 1;
    }
}
