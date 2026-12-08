#include "FileCipher.h"

#include "DimensionalTransform.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace codec_cipher {

namespace {

constexpr std::size_t headerSize = 44;
constexpr std::uint32_t chunkSize = 1024 * 1024;
constexpr std::uint32_t iterations = 600000;
constexpr std::size_t tagSize = 16;
using Header = std::array<std::uint8_t, headerSize>;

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
        if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                header.data() + 20, 16, iterations, EVP_sha256(),
                static_cast<int>(secret_.size()), secret_.data()) != 1) {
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
        std::array<std::uint8_t, headerSize + 9> aad{};
        std::memcpy(aad.data(), header.data(), headerSize);
        put32(aad.data() + headerSize, index);
        put32(aad.data() + headerSize + 4, originalLength);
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

Header newHeader() {
    Header h{};
    constexpr std::uint8_t magic[8] = {'C', 'C', 'F', 'I', 'L', 'E', '1', 0};
    std::memcpy(h.data(), magic, 8);
    h[8] = 1; // format version
    h[9] = 4; // four-dimensional vertex transform
    h[10] = 1; // PBKDF2-HMAC-SHA256
    put32(h.data() + 12, iterations);
    put32(h.data() + 16, chunkSize);
    randomBytes(h.data() + 20, 24); // independent 16-byte salt and 8-byte nonce prefix
    return h;
}

void validateHeader(const Header& h) {
    constexpr std::uint8_t magic[8] = {'C', 'C', 'F', 'I', 'L', 'E', '1', 0};
    if (std::memcmp(h.data(), magic, 8) != 0 || h[8] != 1 || h[9] != 4 ||
        h[10] != 1 || h[11] != 0 || get32(h.data() + 12) != iterations ||
        get32(h.data() + 16) != chunkSize) {
        throw std::runtime_error("Unsupported or damaged file header");
    }
}

void readExact(std::ifstream& in, void* buffer, std::size_t size) {
    in.read(reinterpret_cast<char*>(buffer), static_cast<std::streamsize>(size));
    if (in.gcount() != static_cast<std::streamsize>(size)) {
        throw std::runtime_error("Truncated or unreadable encrypted file");
    }
}

void writeExact(std::ofstream& out, const void* buffer, std::size_t size) {
    out.write(reinterpret_cast<const char*>(buffer), static_cast<std::streamsize>(size));
    if (!out) throw std::runtime_error("Could not write output file");
}

class TemporaryOutput {
public:
    explicit TemporaryOutput(const std::filesystem::path& target) : target_(target) {
        if (std::filesystem::exists(target_)) {
            throw std::runtime_error("Output already exists");
        }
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
            if (!std::filesystem::exists(path_)) {
                stream.open(path_, std::ios::binary | std::ios::trunc);
                if (!stream) throw std::runtime_error("Could not create temporary output");
                return;
            }
        }
        throw std::runtime_error("Could not find a free temporary output name");
    }

    ~TemporaryOutput() {
        stream.close();
        if (!committed_) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
        }
    }

    void commit() {
        stream.flush();
        if (!stream) throw std::runtime_error("Could not flush output file");
        stream.close();
        if (!stream) throw std::runtime_error("Could not close output file");
        if (std::filesystem::exists(target_)) throw std::runtime_error("Output already exists");
        std::filesystem::rename(path_, target_);
        committed_ = true;
    }

    std::ofstream stream;
private:
    std::filesystem::path target_;
    std::filesystem::path path_;
    bool committed_ = false;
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

} // namespace

void encryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password) {
    validateRequest(input, output, password);
    std::ifstream in(input, std::ios::binary);
    if (!in) throw std::runtime_error("Could not open input file");
    const Header header = newHeader();
    AesGcm cipher(password, header);
    TemporaryOutput out(output);
    writeExact(out.stream, header.data(), header.size());
    std::vector<std::uint8_t> data(chunkSize);
    std::uint64_t index = 0;
    for (;;) {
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
        writeExact(out.stream, length.data(), length.size());
        writeExact(out.stream, data.data(), data.size());
        writeExact(out.stream, tag.data(), tag.size());
        ++index;
        data.resize(chunkSize);
    }
    data.clear();
    std::array<std::uint8_t, tagSize> finalTag{};
    cipher.record(true, header, static_cast<std::uint32_t>(index), 0, data, finalTag);
    const std::array<std::uint8_t, 4> finalLength{};
    writeExact(out.stream, finalLength.data(), finalLength.size());
    writeExact(out.stream, finalTag.data(), finalTag.size());
    out.commit();
}

void decryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password) {
    validateRequest(input, output, password);
    std::ifstream in(input, std::ios::binary);
    if (!in) throw std::runtime_error("Could not open input file");
    Header header{};
    readExact(in, header.data(), header.size());
    validateHeader(header);
    AesGcm cipher(password, header);
    TemporaryOutput out(output);
    std::uint64_t index = 0;
    for (;;) {
        std::array<std::uint8_t, 4> length{};
        readExact(in, length.data(), length.size());
        const std::uint32_t original = get32(length.data());
        if (original > chunkSize || index > std::numeric_limits<std::uint32_t>::max() ||
            (original != 0 && index == std::numeric_limits<std::uint32_t>::max())) {
            throw std::runtime_error("Invalid encrypted record");
        }
        const std::size_t padded = (original + 15u) & ~15u;
        std::vector<std::uint8_t> data(padded);
        std::array<std::uint8_t, tagSize> tag{};
        if (padded) readExact(in, data.data(), data.size());
        readExact(in, tag.data(), tag.size());
        cipher.record(false, header, static_cast<std::uint32_t>(index), original, data, tag);
        if (original == 0) {
            if (in.peek() != std::char_traits<char>::eof() || in.bad()) {
                throw std::runtime_error("Trailing data after final record");
            }
            out.commit();
            return;
        }
        for (std::size_t offset = 0; offset < data.size(); offset += 16) {
            inverseTransform4D(data.data() + offset);
        }
        for (std::size_t i = original; i < data.size(); ++i) {
            if (data[i] != 0) throw std::runtime_error("Invalid dimensional padding");
        }
        writeExact(out.stream, data.data(), original);
        ++index;
    }
}

} // namespace codec_cipher
