#include "FileCipher.h"
#include "FileCipherFormat.h"

#include "DimensionalTransform.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <vector>
#include <argon2.h>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <aclapi.h>
#else
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
#elif defined(__APPLE__)
#include <sys/clonefile.h>
#include <sys/stdio.h>
#endif
#endif

namespace codec_cipher {

namespace {

constexpr std::size_t v1HeaderSize = 44;
constexpr std::size_t v2HeaderSize = 52;
constexpr std::uint32_t chunkSize = 1024 * 1024;
constexpr std::uint32_t iterations = 600000;
constexpr std::uint32_t argonPasses = 3;
constexpr std::uint32_t argonMemoryKiB = 65536;
constexpr std::uint32_t argonLanes = 4;
constexpr std::size_t tagSize = 16;
using Header = std::vector<std::uint8_t>;

#ifdef _WIN32
void checked(NTSTATUS status, const char* operation) {
    if (!BCRYPT_SUCCESS(status)) {
        throw std::runtime_error(operation);
    }
}
#endif

void put32(std::uint8_t* p, std::uint32_t n) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(n >> (8 * i));
}

std::uint32_t get32(const std::uint8_t* p) {
    std::uint32_t n = 0;
    for (unsigned i = 0; i < 4; ++i) n |= std::uint32_t(p[i]) << (8 * i);
    return n;
}

void randomBytes(std::uint8_t* bytes, std::size_t count) {
#ifdef _WIN32
    checked(BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(count),
                            BCRYPT_USE_SYSTEM_PREFERRED_RNG), "Random generation failed");
#else
    if (RAND_bytes(bytes, static_cast<int>(count)) != 1) {
        throw std::runtime_error("Random generation failed");
    }
#endif
}

class AesGcm {
public:
    AesGcm(const std::string& password, const Header& header) {
#ifdef _WIN32
        if (header[8] == 2) {
            if (argon2_hash(argonPasses, argonMemoryKiB, argonLanes,
                    password.data(), password.size(), header.data() + 20, 16,
                    secret_.data(), secret_.size(), nullptr, 0,
                    Argon2_id, ARGON2_VERSION_13) != ARGON2_OK) {
                SecureZeroMemory(secret_.data(), secret_.size());
                throw std::runtime_error("Argon2id key derivation failed");
            }
        } else {
            BCRYPT_ALG_HANDLE prf = nullptr;
            checked(BCryptOpenAlgorithmProvider(&prf, BCRYPT_SHA256_ALGORITHM, nullptr,
                                                BCRYPT_ALG_HANDLE_HMAC_FLAG), "SHA-256 provider failed");
            try {
                checked(BCryptDeriveKeyPBKDF2(prf,
                        reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
                        static_cast<ULONG>(password.size()),
                        const_cast<PUCHAR>(header.data() + 20), 16, iterations,
                        secret_.data(), static_cast<ULONG>(secret_.size()), 0),
                        "Password derivation failed");
            } catch (...) {
                BCryptCloseAlgorithmProvider(prf, 0);
                SecureZeroMemory(secret_.data(), secret_.size());
                throw;
            }
            BCryptCloseAlgorithmProvider(prf, 0);
        }

        try {
            checked(BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_AES_ALGORITHM, nullptr, 0),
                    "AES provider failed");
            checked(BCryptSetProperty(algorithm_, BCRYPT_CHAINING_MODE,
                    reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                    sizeof(BCRYPT_CHAIN_MODE_GCM), 0), "AES-GCM setup failed");
            BCRYPT_AUTH_TAG_LENGTHS_STRUCT lengths{};
            ULONG received = 0;
            checked(BCryptGetProperty(algorithm_, BCRYPT_AUTH_TAG_LENGTH,
                    reinterpret_cast<PUCHAR>(&lengths), sizeof(lengths), &received, 0),
                    "AES-GCM tag query failed");
            if (received != sizeof(lengths) || lengths.dwMinLength > tagSize ||
                lengths.dwMaxLength < tagSize) {
                throw std::runtime_error("AES-GCM does not support 16-byte tags");
            }
            ULONG objectSize = 0;
            checked(BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH,
                    reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize), &received, 0),
                    "AES key size query failed");
            keyObject_.resize(objectSize);
            checked(BCryptGenerateSymmetricKey(algorithm_, &key_, keyObject_.data(), objectSize,
                    secret_.data(), static_cast<ULONG>(secret_.size()), 0),
                    "AES key creation failed");
        } catch (...) {
            cleanup();
            throw;
        }
#else
        if (header[8] == 2) {
            if (argon2_hash(argonPasses, argonMemoryKiB, argonLanes,
                    password.data(), password.size(), header.data() + 20, 16,
                    secret_.data(), secret_.size(), nullptr, 0,
                    Argon2_id, ARGON2_VERSION_13) != ARGON2_OK) {
                OPENSSL_cleanse(secret_.data(), secret_.size());
                throw std::runtime_error("Argon2id key derivation failed");
            }
        } else if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                       header.data() + 20, 16, iterations, EVP_sha256(),
                       static_cast<int>(secret_.size()), secret_.data()) != 1) {
            OPENSSL_cleanse(secret_.data(), secret_.size());
            throw std::runtime_error("Password derivation failed");
        }
#endif
    }

    ~AesGcm() { cleanup(); }
    AesGcm(const AesGcm&) = delete;
    AesGcm& operator=(const AesGcm&) = delete;

    void record(bool encrypt, const Header& header, std::uint32_t index,
                std::uint32_t originalLength, std::vector<std::uint8_t>& data,
                std::array<std::uint8_t, tagSize>& tag) {
        std::array<std::uint8_t, 12> nonce{};
        std::memcpy(nonce.data(), header.data() + 36, 8);
        put32(nonce.data() + 8, index);
        std::vector<std::uint8_t> aad(header.size() + 9);
        std::memcpy(aad.data(), header.data(), header.size());
        put32(aad.data() + header.size(), index);
        put32(aad.data() + header.size() + 4, originalLength);
        aad.back() = originalLength == 0 ? 1 : 0;
#ifdef _WIN32
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce = nonce.data();
        auth.cbNonce = static_cast<ULONG>(nonce.size());
        auth.pbAuthData = aad.data();
        auth.cbAuthData = static_cast<ULONG>(aad.size());
        auth.pbTag = tag.data();
        auth.cbTag = static_cast<ULONG>(tag.size());
        std::uint8_t dummy = 0;
        PUCHAR buffer = data.empty() ? &dummy : data.data();
        ULONG written = 0;
        const ULONG size = static_cast<ULONG>(data.size());
        const NTSTATUS status = encrypt
            ? BCryptEncrypt(key_, buffer, size, &auth, nullptr, 0, buffer, size, &written, 0)
            : BCryptDecrypt(key_, buffer, size, &auth, nullptr, 0, buffer, size, &written, 0);
        if (!BCRYPT_SUCCESS(status)) {
            throw std::runtime_error(encrypt ? "Encryption failed" :
                                     "Authentication failed (wrong password or damaged file)");
        }
        if (written != size) throw std::runtime_error("Unexpected AES-GCM output size");
#else
        using Context = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
        Context context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        if (!context) throw std::runtime_error("AES-GCM context creation failed");
        std::uint8_t dummy = 0;
        std::uint8_t* buffer = data.empty() ? &dummy : data.data();
        int written = 0;
        int finalWritten = 0;
        const int size = static_cast<int>(data.size());
        const int aadSize = static_cast<int>(aad.size());
        bool good = false;
        if (encrypt) {
            good = EVP_EncryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr,
                                     nullptr, nullptr) == 1 &&
                   EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN,
                                       static_cast<int>(nonce.size()), nullptr) == 1 &&
                   EVP_EncryptInit_ex(context.get(), nullptr, nullptr,
                                      secret_.data(), nonce.data()) == 1 &&
                   EVP_EncryptUpdate(context.get(), nullptr, &written,
                                     aad.data(), aadSize) == 1 &&
                   EVP_EncryptUpdate(context.get(), buffer, &written,
                                     buffer, size) == 1 && written == size &&
                   EVP_EncryptFinal_ex(context.get(), &dummy, &finalWritten) == 1 &&
                   finalWritten == 0 &&
                   EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_GET_TAG,
                                       static_cast<int>(tag.size()), tag.data()) == 1;
        } else {
            good = EVP_DecryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr,
                                     nullptr, nullptr) == 1 &&
                   EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN,
                                       static_cast<int>(nonce.size()), nullptr) == 1 &&
                   EVP_DecryptInit_ex(context.get(), nullptr, nullptr,
                                      secret_.data(), nonce.data()) == 1 &&
                   EVP_DecryptUpdate(context.get(), nullptr, &written,
                                     aad.data(), aadSize) == 1 &&
                   EVP_DecryptUpdate(context.get(), buffer, &written,
                                     buffer, size) == 1 && written == size &&
                   EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_TAG,
                                       static_cast<int>(tag.size()), tag.data()) == 1 &&
                   EVP_DecryptFinal_ex(context.get(), &dummy, &finalWritten) == 1 &&
                   finalWritten == 0;
        }
        if (!good) {
            throw std::runtime_error(encrypt ? "Encryption failed" :
                                     "Authentication failed (wrong password or damaged file)");
        }
#endif
    }

private:
    void cleanup() {
#ifdef _WIN32
        if (key_) BCryptDestroyKey(key_);
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
        if (!keyObject_.empty()) SecureZeroMemory(keyObject_.data(), keyObject_.size());
        SecureZeroMemory(secret_.data(), secret_.size());
#else
        OPENSSL_cleanse(secret_.data(), secret_.size());
#endif
    }
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
    std::vector<std::uint8_t> keyObject_;
#endif
    std::array<std::uint8_t, 32> secret_{};
};

bool validUtf8(const std::string& value) {
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<std::uint8_t>(value[i]);
        if (first < 0x80) { ++i; continue; }
        unsigned followers = 0;
        if (first >= 0xc2 && first <= 0xdf) followers = 1;
        else if (first >= 0xe0 && first <= 0xef) followers = 2;
        else if (first >= 0xf0 && first <= 0xf4) followers = 3;
        else return false;
        if (value.size() - i <= followers) return false;
        const auto second = static_cast<std::uint8_t>(value[i + 1]);
        if (second < 0x80 || second > 0xbf ||
            (first == 0xe0 && second < 0xa0) ||
            (first == 0xed && second > 0x9f) ||
            (first == 0xf0 && second < 0x90) ||
            (first == 0xf4 && second > 0x8f)) return false;
        for (unsigned j = 2; j <= followers; ++j) {
            const auto continuation = static_cast<std::uint8_t>(value[i + j]);
            if (continuation < 0x80 || continuation > 0xbf) return false;
        }
        i += followers + 1;
    }
    return true;
}

Header newHeader(std::uint8_t version) {
    Header h(version == 2 ? v2HeaderSize : v1HeaderSize);
    constexpr std::uint8_t magic[8] = {'C', 'C', 'F', 'I', 'L', 'E', '1', 0};
    std::memcpy(h.data(), magic, 8);
    h[6] = version == 2 ? '2' : '1';
    h[8] = version;
    h[9] = 4; // four-dimensional vertex transform
    h[10] = version == 2 ? 2 : 1; // Argon2id or PBKDF2-HMAC-SHA256
    put32(h.data() + 12, version == 2 ? argonPasses : iterations);
    put32(h.data() + 16, chunkSize);
    randomBytes(h.data() + 20, 24); // independent 16-byte salt and 8-byte nonce prefix
    if (version == 2) {
        put32(h.data() + 44, argonMemoryKiB);
        put32(h.data() + 48, argonLanes);
    }
    return h;
}

void readExact(std::ifstream& in, void* buffer, std::size_t size) {
    in.read(reinterpret_cast<char*>(buffer), static_cast<std::streamsize>(size));
    if (in.gcount() != static_cast<std::streamsize>(size)) {
        throw std::runtime_error("Truncated or unreadable encrypted file");
    }
}

class TemporaryOutput {
public:
    explicit TemporaryOutput(const std::filesystem::path& target, bool plaintext = false)
        : target_(target) {
        if (std::filesystem::symlink_status(target_).type() != std::filesystem::file_type::not_found) {
            throw std::runtime_error("Output already exists");
        }
#ifdef __linux__
        // An unnamed inode cannot leave a plaintext remnant after a process
        // crash. Use the named path below on filesystems without O_TMPFILE.
        if (plaintext && std::filesystem::is_directory("/proc/self/fd")) {
            const auto directory = target_.has_parent_path() ? target_.parent_path()
                                                              : std::filesystem::path(".");
            fd_ = ::open(directory.c_str(), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
            if (fd_ >= 0) {
                anonymous_ = true;
                return;
            }
            if (errno != EOPNOTSUPP && errno != EINVAL && errno != EISDIR) {
                throw std::system_error(errno, std::generic_category(),
                                        "Could not create temporary output");
            }
        }
#endif
        std::array<std::uint8_t, 8> suffix{};
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            randomBytes(suffix.data(), suffix.size());
            static constexpr char digits[] = "0123456789abcdef";
            std::string hex;
            for (auto b : suffix) {
                hex += digits[b >> 4];
                hex += digits[b & 15];
            }
            path_ = target_;
            path_ += ".tmp." + hex;
#ifdef _WIN32
            const DWORD access = GENERIC_WRITE | (plaintext ? DELETE : 0);
            file_ = CreateFileW(path_.c_str(), access, 0, security_.attributes(), CREATE_NEW,
                                FILE_ATTRIBUTE_TEMPORARY, nullptr);
            if (file_ != INVALID_HANDLE_VALUE) {
                if (plaintext) {
                    FILE_DISPOSITION_INFO disposition{TRUE};
                    if (!SetFileInformationByHandle(file_, FileDispositionInfo,
                                                    &disposition, sizeof(disposition))) {
                        const DWORD markError = GetLastError();
                        CloseHandle(file_);
                        file_ = INVALID_HANDLE_VALUE;
                        DeleteFileW(path_.c_str());
                        throw std::system_error(markError, std::system_category(),
                                                "Could not protect temporary plaintext from a crash");
                    }
                    deleteOnClose_ = true;
                }
                return;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) {
                throw std::system_error(error, std::system_category(), "Could not create temporary output");
            }
#else
            fd_ = ::open(path_.c_str(), (plaintext ? O_RDWR : O_WRONLY) |
                                             O_CREAT | O_EXCL | O_CLOEXEC, 0600);
            if (fd_ >= 0) {
#ifdef __APPLE__
                if (plaintext) {
                    // Probe this volume with an empty clone before writing any
                    // plaintext. APFS can clone the same open inode after its
                    // name has been removed; unsupported volumes retain the
                    // existing private named-temp path.
                    auto probe = path_;
                    probe += ".clone-probe";
                    if (::fclonefileat(fd_, AT_FDCWD, probe.c_str(), 0) == 0) {
                        const int probeRemoval = ::unlink(probe.c_str());
                        const int probeError = errno;
                        const int sourceRemoval = probeRemoval == 0 ?
                            ::unlink(path_.c_str()) : -1;
                        const int sourceError = errno;
                        if (probeRemoval != 0 || sourceRemoval != 0) {
                            ::close(fd_);
                            fd_ = -1;
                            ::unlink(path_.c_str());
                            if (probeRemoval != 0) {
                                throw std::system_error(probeError, std::generic_category(),
                                                        "Could not remove macOS clone probe");
                            }
                            throw std::system_error(sourceError, std::generic_category(),
                                                    "Could not unlink temporary plaintext");
                        }
                        anonymous_ = true;
                        path_.clear();
                        return;
                    }
                    const int cloneError = errno;
                    if (cloneError != ENOTSUP && cloneError != ENOSYS) {
                        ::close(fd_);
                        fd_ = -1;
                        ::unlink(path_.c_str());
                        throw std::system_error(cloneError, std::generic_category(),
                                                "Could not probe macOS clone support");
                    }
                }
#endif
                return;
            }
            if (errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(), "Could not create temporary output");
            }
#endif
        }
        throw std::runtime_error("Could not find a free temporary output name");
    }

    ~TemporaryOutput() {
#ifdef _WIN32
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
        if (fd_ >= 0) ::close(fd_);
#endif
        if (!committed_ && !path_.empty()) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
        }
    }

    void write(const void* buffer, std::size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(buffer);
        while (size != 0) {
#ifdef _WIN32
            DWORD written = 0;
            const DWORD amount = static_cast<DWORD>(std::min<std::size_t>(size, 1024 * 1024));
            if (!WriteFile(file_, bytes, amount, &written, nullptr) || written == 0) {
                throw std::runtime_error("Could not write output file");
            }
#else
            const ssize_t written = ::write(fd_, bytes, std::min<std::size_t>(size, 1024 * 1024));
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) {
                throw std::system_error(errno, std::generic_category(), "Could not write output file");
            }
#endif
            bytes += written;
            size -= written;
        }
    }

    void commit() {
#ifdef _WIN32
        if (!FlushFileBuffers(file_)) throw std::runtime_error("Could not flush output file");
        if (deleteOnClose_) {
            // A crash during writing closes the handle and deletes the temp.
            // Clearing this mark immediately before rename leaves a brief
            // publication window; handle-based rename keeps it as short as
            // the platform API permits and never replaces a destination.
            const std::size_t prefixBytes = offsetof(FILE_RENAME_INFO, FileName) +
                                            sizeof(wchar_t);
            if (target_.native().size() >
                (std::numeric_limits<DWORD>::max() - prefixBytes) / sizeof(wchar_t)) {
                throw std::runtime_error("Output path is too long");
            }
            const std::size_t nameBytes = target_.native().size() * sizeof(wchar_t);
            const std::size_t bufferSize = prefixBytes + nameBytes;
            std::vector<std::uint8_t> buffer(bufferSize);
            auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
            rename->ReplaceIfExists = FALSE;
            rename->RootDirectory = nullptr;
            rename->FileNameLength = static_cast<DWORD>(nameBytes);
            std::memcpy(rename->FileName, target_.c_str(), nameBytes);
            FILE_DISPOSITION_INFO disposition{FALSE};
            if (!SetFileInformationByHandle(file_, FileDispositionInfo,
                                            &disposition, sizeof(disposition))) {
                throw std::system_error(GetLastError(), std::system_category(),
                                        "Could not prepare temporary plaintext for publication");
            }
            deleteOnClose_ = false;
            if (!SetFileInformationByHandle(file_, FileRenameInfo, rename,
                                            static_cast<DWORD>(buffer.size()))) {
                const DWORD renameError = GetLastError();
                disposition.DeleteFile = TRUE;
                deleteOnClose_ = SetFileInformationByHandle(file_, FileDispositionInfo,
                                                             &disposition, sizeof(disposition)) != 0;
                throw std::system_error(renameError, std::system_category(),
                                        "Could not publish output without overwriting another file");
            }
            committed_ = true;
            if (!CloseHandle(file_)) {
                file_ = INVALID_HANDLE_VALUE;
                throw std::runtime_error("Output saved but could not close temporary handle");
            }
            file_ = INVALID_HANDLE_VALUE;
            return;
        }
        if (!CloseHandle(file_)) throw std::runtime_error("Could not close output file");
        file_ = INVALID_HANDLE_VALUE;
        if (!MoveFileExW(path_.c_str(), target_.c_str(), MOVEFILE_WRITE_THROUGH)) {
            throw std::system_error(GetLastError(), std::system_category(),
                                    "Could not publish output without overwriting another file");
        }
#else
        if (::fsync(fd_) != 0) {
            throw std::system_error(errno, std::generic_category(), "Could not flush output file");
        }
#ifdef __linux__
        if (anonymous_) {
            // AT_EMPTY_PATH needs CAP_DAC_READ_SEARCH. The procfs route also
            // links this exact open inode and works for unprivileged users.
            if (::linkat(fd_, "", AT_FDCWD, target_.c_str(), AT_EMPTY_PATH) != 0) {
                if (errno != EPERM && errno != EACCES && errno != ENOENT) {
                    throw std::system_error(errno, std::generic_category(),
                                            "Could not publish output without overwriting another file");
                }
                const std::string procPath = "/proc/self/fd/" + std::to_string(fd_);
                if (::linkat(AT_FDCWD, procPath.c_str(), AT_FDCWD,
                             target_.c_str(), AT_SYMLINK_FOLLOW) != 0) {
                    throw std::system_error(errno, std::generic_category(),
                                            "Could not publish output without overwriting another file");
                }
            }
            committed_ = true;
            if (::close(fd_) != 0) {
                fd_ = -1;
                throw std::system_error(errno, std::generic_category(),
                                        "Output saved but could not close temporary handle");
            }
            fd_ = -1;
            return;
        }
#elif defined(__APPLE__)
        if (anonymous_) {
            // Resolve the parent once, then check only the final name for
            // symlinks. macOS commonly has a symlink in /var, so passing an
            // absolute path with CLONE_NOFOLLOW_ANY rejects valid outputs.
            const auto parent = target_.has_parent_path() ? target_.parent_path()
                                                            : std::filesystem::path(".");
            const int directoryFd = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (directoryFd < 0) {
                throw std::system_error(errno, std::generic_category(),
                                        "Could not open output directory");
            }
            const auto name = target_.filename().native();
            const int result = ::fclonefileat(fd_, directoryFd, name.c_str(),
                                              CLONE_NOFOLLOW_ANY);
            const int cloneError = errno;
            ::close(directoryFd);
            if (result != 0) {
                throw std::system_error(cloneError, std::generic_category(),
                                        "Could not publish output without overwriting another file");
            }
            committed_ = true;
            if (::close(fd_) != 0) {
                fd_ = -1;
                throw std::system_error(errno, std::generic_category(),
                                        "Output saved but could not close temporary handle");
            }
            fd_ = -1;
            return;
        }
#endif
        if (::close(fd_) != 0) {
            fd_ = -1;
            throw std::system_error(errno, std::generic_category(), "Could not close output file");
        }
        fd_ = -1;
#ifdef __linux__
        // On supporting filesystems this publishes and removes the temporary
        // name in one operation, without replacing a concurrent destination.
        if (::syscall(SYS_renameat2, AT_FDCWD, path_.c_str(), AT_FDCWD,
                      target_.c_str(), RENAME_NOREPLACE) == 0) {
            committed_ = true;
            return;
        }
        if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) {
            throw std::system_error(errno, std::generic_category(),
                                    "Could not publish output without overwriting another file");
        }
#elif defined(__APPLE__)
        if (::renamex_np(path_.c_str(), target_.c_str(), RENAME_EXCL) == 0) {
            committed_ = true;
            return;
        }
        if (errno != EINVAL && errno != ENOTSUP) {
            throw std::system_error(errno, std::generic_category(),
                                    "Could not publish output without overwriting another file");
        }
#endif
        // A filesystem without exclusive rename still gets no-overwrite
        // publication; a crash between these calls can leave both names.
        if (::link(path_.c_str(), target_.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "Could not publish output without overwriting another file");
        }
#endif
        committed_ = true;
#ifndef _WIN32
        if (::unlink(path_.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "Output saved but temporary cleanup failed");
        }
#endif
    }

private:
#ifdef _WIN32
    class PrivateFileSecurity {
    public:
        PrivateFileSecurity() {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
                throw std::system_error(GetLastError(), std::system_category(),
                                        "Could not inspect current Windows user");
            }
            DWORD size = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &size);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
                const DWORD error = GetLastError();
                CloseHandle(token);
                throw std::system_error(error, std::system_category(),
                                        "Could not size current Windows user token");
            }
            std::vector<std::uint64_t> buffer((size + 7) / 8);
            if (!GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
                const DWORD error = GetLastError();
                CloseHandle(token);
                throw std::system_error(error, std::system_category(),
                                        "Could not read current Windows user token");
            }
            CloseHandle(token);

            EXPLICIT_ACCESSW access{};
            access.grfAccessPermissions = FILE_ALL_ACCESS;
            access.grfAccessMode = SET_ACCESS;
            access.grfInheritance = NO_INHERITANCE;
            access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
            access.Trustee.TrusteeType = TRUSTEE_IS_USER;
            access.Trustee.ptstrName = reinterpret_cast<LPWSTR>(
                reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid);
            const DWORD result = SetEntriesInAclW(1, &access, nullptr, &acl_);
            if (result != ERROR_SUCCESS) {
                if (acl_) LocalFree(acl_);
                throw std::system_error(result, std::system_category(),
                                        "Could not create private output permissions");
            }
            if (!InitializeSecurityDescriptor(&descriptor_, SECURITY_DESCRIPTOR_REVISION) ||
                !SetSecurityDescriptorDacl(&descriptor_, TRUE, acl_, FALSE) ||
                !SetSecurityDescriptorControl(&descriptor_, SE_DACL_PROTECTED,
                                              SE_DACL_PROTECTED)) {
                const DWORD error = GetLastError();
                LocalFree(acl_);
                throw std::system_error(error, std::system_category(),
                                        "Could not protect output permissions");
            }
            attributes_.nLength = sizeof(attributes_);
            attributes_.lpSecurityDescriptor = &descriptor_;
            attributes_.bInheritHandle = FALSE;
        }

        ~PrivateFileSecurity() { if (acl_) LocalFree(acl_); }
        PrivateFileSecurity(const PrivateFileSecurity&) = delete;
        PrivateFileSecurity& operator=(const PrivateFileSecurity&) = delete;
        SECURITY_ATTRIBUTES* attributes() { return &attributes_; }

    private:
        PACL acl_ = nullptr;
        SECURITY_DESCRIPTOR descriptor_{};
        SECURITY_ATTRIBUTES attributes_{};
    } security_;
#endif
    std::filesystem::path target_;
    std::filesystem::path path_;
    bool committed_ = false;
#ifdef _WIN32
    HANDLE file_ = INVALID_HANDLE_VALUE;
    bool deleteOnClose_ = false;
#else
    int fd_ = -1;
#ifdef __linux__
    bool anonymous_ = false;
#elif defined(__APPLE__)
    bool anonymous_ = false;
#endif
#endif
};

void validateRequest(const std::filesystem::path& input,
                     const std::filesystem::path& output,
                     const std::string& password) {
    if (input.empty() || output.empty()) throw std::invalid_argument("Input and output paths are required");
    if (password.empty()) throw std::invalid_argument("Password cannot be empty");
    if (password.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("Password is too long");
    }
    if (!std::filesystem::is_regular_file(input)) throw std::runtime_error("Input is not a regular file");
    if (std::filesystem::exists(output)) throw std::runtime_error("Output already exists");
}

void checkCancellation(const FileOperationOptions& options) {
    if (options.cancel && options.cancel->load()) {
        throw std::runtime_error("Operation cancelled");
    }
}

void reportProgress(const FileOperationOptions& options, std::uint64_t done,
                    std::uint64_t total) {
    if (options.progress) options.progress(done, total);
}

} // namespace

namespace format {

std::size_t headerSize(const std::uint8_t* prefix, std::size_t available) {
    if (available < 8 || !prefix) throw std::runtime_error("Unsupported or damaged file header");
    if (std::memcmp(prefix, "CCFILE1\0", 8) == 0) return v1HeaderSize;
    if (std::memcmp(prefix, "CCFILE2\0", 8) == 0) return v2HeaderSize;
    throw std::runtime_error("Unsupported or damaged file header");
}

void validateHeader(const std::uint8_t* h, std::size_t size) {
    if (!h || size < v1HeaderSize) throw std::runtime_error("Unsupported or damaged file header");
    const bool v1 = size == v1HeaderSize &&
                    headerSize(h, size) == v1HeaderSize && h[8] == 1 &&
                    h[9] == 4 && h[10] == 1 && h[11] == 0 &&
                    get32(h + 12) == iterations && get32(h + 16) == chunkSize;
    const bool v2 = size == v2HeaderSize &&
                    headerSize(h, size) == v2HeaderSize && h[8] == 2 &&
                    h[9] == 4 && h[10] == 2 && h[11] == 0 &&
                    get32(h + 12) == argonPasses && get32(h + 16) == chunkSize &&
                    get32(h + 44) == argonMemoryKiB && get32(h + 48) == argonLanes;
    if (!v1 && !v2) throw std::runtime_error("Unsupported or damaged file header");
}

RecordShape parseRecordLength(const std::uint8_t* bytes, std::size_t available,
                              std::uint64_t index) {
    if (!bytes || available < 4) throw std::runtime_error("Invalid encrypted record");
    const std::uint32_t original = get32(bytes);
    if (original > chunkSize || index > std::numeric_limits<std::uint32_t>::max() ||
        (original != 0 && index == std::numeric_limits<std::uint32_t>::max())) {
        throw std::runtime_error("Invalid encrypted record");
    }
    return {original, (original + 15u) & ~std::size_t{15}, original == 0};
}

} // namespace format

std::string generatePassword() {
    std::array<std::uint8_t, 32> entropy{};
    randomBytes(entropy.data(), entropy.size());
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.resize(entropy.size() * 2);
    for (std::size_t i = 0; i < entropy.size(); ++i) {
        result[2 * i] = hex[entropy[i] >> 4];
        result[2 * i + 1] = hex[entropy[i] & 15];
    }
#ifdef _WIN32
    SecureZeroMemory(entropy.data(), entropy.size());
#else
    OPENSSL_cleanse(entropy.data(), entropy.size());
#endif
    return result;
}

void encryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password,
                 const FileOperationOptions& options) {
    validateRequest(input, output, password);
    if (options.formatVersion != 1 && options.formatVersion != 2) {
        throw std::invalid_argument("Unsupported output format version");
    }
    if (options.formatVersion == 2 && !validUtf8(password)) {
        throw std::invalid_argument("Version 2 password must be valid UTF-8");
    }
    checkCancellation(options);
    const std::uint64_t total = std::filesystem::file_size(input);
    std::ifstream in(input, std::ios::binary);
    if (!in) throw std::runtime_error("Could not open input file");
    const Header header = newHeader(options.formatVersion);
    AesGcm cipher(password, header);
    TemporaryOutput out(output);
    reportProgress(options, 0, total);
    out.write(header.data(), header.size());
    std::vector<std::uint8_t> data(chunkSize);
    std::uint64_t index = 0;
    std::uint64_t done = 0;
    for (;;) {
        checkCancellation(options);
        in.read(reinterpret_cast<char*>(data.data()), chunkSize);
        const auto count = in.gcount();
        if (in.bad()) throw std::runtime_error("Could not read input file");
        if (count == 0) break;
        if (index >= std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("File exceeds the format's record limit");
        }
        const std::uint32_t original = static_cast<std::uint32_t>(count);
        data.resize((original + 15u) & ~15u);
        std::fill(data.begin() + original, data.end(), 0);
        for (std::size_t offset = 0; offset < data.size(); offset += 16) {
            transform4D(data.data() + offset);
        }
        std::array<std::uint8_t, tagSize> tag{};
        cipher.record(true, header, static_cast<std::uint32_t>(index), original, data, tag);
        std::array<std::uint8_t, 4> length{};
        put32(length.data(), original);
        out.write(length.data(), length.size());
        out.write(data.data(), data.size());
        out.write(tag.data(), tag.size());
        done += original;
        reportProgress(options, done, total);
        ++index;
        data.resize(chunkSize);
    }
    data.clear();
    std::array<std::uint8_t, tagSize> finalTag{};
    cipher.record(true, header, static_cast<std::uint32_t>(index), 0, data, finalTag);
    const std::array<std::uint8_t, 4> finalLength{};
    out.write(finalLength.data(), finalLength.size());
    out.write(finalTag.data(), finalTag.size());
    checkCancellation(options);
    reportProgress(options, total, total);
    out.commit();
}

void decryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password,
                 const FileOperationOptions& options) {
    validateRequest(input, output, password);
    checkCancellation(options);
    const std::uint64_t total = std::filesystem::file_size(input);
    std::ifstream in(input, std::ios::binary);
    if (!in) throw std::runtime_error("Could not open input file");
    std::array<std::uint8_t, 8> prefix{};
    readExact(in, prefix.data(), prefix.size());
    const std::size_t headerLength = format::headerSize(prefix.data(), prefix.size());
    Header header(headerLength);
    std::memcpy(header.data(), prefix.data(), prefix.size());
    readExact(in, header.data() + prefix.size(), header.size() - prefix.size());
    format::validateHeader(header.data(), header.size());
    if (header[8] == 2 && !validUtf8(password)) {
        throw std::invalid_argument("Version 2 password must be valid UTF-8");
    }
    AesGcm cipher(password, header);
    reportProgress(options, 0, total);
    const auto pass = [&](TemporaryOutput* out) {
        std::uint64_t index = 0;
        std::uint64_t done = header.size();
        for (;;) {
            checkCancellation(options);
            std::array<std::uint8_t, 4> length{};
            readExact(in, length.data(), length.size());
            const auto shape = format::parseRecordLength(length.data(), length.size(), index);
            const std::uint32_t original = shape.originalLength;
            const std::size_t padded = shape.paddedLength;
            std::vector<std::uint8_t> data(padded);
            std::array<std::uint8_t, tagSize> tag{};
            if (padded) readExact(in, data.data(), data.size());
            readExact(in, tag.data(), tag.size());
            cipher.record(false, header, static_cast<std::uint32_t>(index), original, data, tag);
            done += length.size() + padded + tag.size();
            if (original == 0) {
                if (in.peek() != std::char_traits<char>::eof() || in.bad()) {
                    throw std::runtime_error("Trailing data after final record");
                }
                checkCancellation(options);
                reportProgress(options, out ? total : total / 2, total);
                return;
            }
            for (std::size_t offset = 0; offset < data.size(); offset += 16) {
                inverseTransform4D(data.data() + offset);
            }
            for (std::size_t i = original; i < data.size(); ++i) {
                if (data[i] != 0) throw std::runtime_error("Invalid dimensional padding");
            }
            if (out) out->write(data.data(), original);
            const std::uint64_t bounded = std::min(done, total);
            reportProgress(options, (out ? total / 2 : 0) + bounded / 2, total);
            ++index;
        }
    };

    // Do not create any plaintext file until every record and the final tag
    // have authenticated. Recheck while writing in case the input changes.
    pass(nullptr);
    in.clear();
    in.seekg(static_cast<std::streamoff>(header.size()), std::ios::beg);
    if (!in) throw std::runtime_error("Could not reread encrypted file");
    checkCancellation(options);
    TemporaryOutput out(output, true);
    pass(&out);
    checkCancellation(options);
    out.commit();
}

} // namespace codec_cipher
