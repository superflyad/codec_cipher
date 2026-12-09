#include "Edge.h"
#include "FileCipher.h"
#include "Laboratory.h"
#include "Node.h"
#include "Persistence.h"
#include "TerminalView.h"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <openssl/crypto.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {
class SensitivePassword {
public:
    SensitivePassword() = default;
    SensitivePassword(const SensitivePassword&) = delete;
    SensitivePassword& operator=(const SensitivePassword&) = delete;
    ~SensitivePassword() {
        if (bytes_.empty()) return;
#ifdef _WIN32
        SecureZeroMemory(bytes_.data(), bytes_.size());
#else
        OPENSSL_cleanse(bytes_.data(), bytes_.size());
#endif
    }

    std::string& value() noexcept { return bytes_; }
    const std::string& value() const noexcept { return bytes_; }

private:
    std::string bytes_;
};

class HiddenPasswordInput {
public:
    HiddenPasswordInput() {
#ifdef _WIN32
        input_ = GetStdHandle(STD_INPUT_HANDLE);
        active_ = input_ != INVALID_HANDLE_VALUE &&
                  GetConsoleMode(input_, &original_) != 0;
        if (active_ && !SetConsoleMode(input_, original_ & ~ENABLE_ECHO_INPUT)) {
            throw std::runtime_error("Could not hide password input");
        }
#else
        active_ = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &original_) == 0;
        if (active_) {
            termios hidden = original_;
            hidden.c_lflag &= ~ECHO;
            if (tcsetattr(STDIN_FILENO, TCSANOW, &hidden) != 0) {
                throw std::runtime_error("Could not hide password input");
            }
        }
#endif
    }

    ~HiddenPasswordInput() {
        if (!active_) return;
#ifdef _WIN32
        SetConsoleMode(input_, original_);
#else
        tcsetattr(STDIN_FILENO, TCSANOW, &original_);
#endif
        std::cerr << '\n';
    }
    HiddenPasswordInput(const HiddenPasswordInput&) = delete;
    HiddenPasswordInput& operator=(const HiddenPasswordInput&) = delete;

private:
#ifdef _WIN32
    HANDLE input_ = INVALID_HANDLE_VALUE;
    DWORD original_ = 0;
#else
    termios original_{};
#endif
    bool active_ = false;
};

#ifdef _WIN32
class ConsolePasswordEncoding {
public:
    explicit ConsolePasswordEncoding(bool utf8) {
        DWORD mode = 0;
        if (!utf8 || !GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)) return;
        previous_ = GetConsoleCP();
        if (!previous_ || !SetConsoleCP(CP_UTF8)) {
            throw std::runtime_error("Could not select UTF-8 console input");
        }
        changed_ = true;
    }

    ~ConsolePasswordEncoding() {
        if (changed_) SetConsoleCP(previous_);
    }

private:
    UINT previous_ = 0;
    bool changed_ = false;
};

bool isV2Input(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    char prefix[8]{};
    in.read(prefix, sizeof(prefix));
    return in.gcount() == sizeof(prefix) &&
           std::memcmp(prefix, "CCFILE2\0", sizeof(prefix)) == 0;
}
#endif

std::string readLine(const std::string& prompt) {
    std::cout << prompt;
    std::string value;
    std::getline(std::cin, value);
    return value;
}

void readPassword(const char* prompt, std::string& password) {
    std::cerr << prompt;
    HiddenPasswordInput hidden;
    std::getline(std::cin, password);
    if (!std::cin) throw std::runtime_error("Could not read password");
}

std::vector<double> readValues() {
    while (true) {
        const std::string line = readLine("Enter numeric values separated by spaces: ");
        std::istringstream stream(line);
        std::vector<double> values;
        double value = 0.0;

        while (stream >> value) {
            values.push_back(value);
        }

        if (!values.empty() && stream.eof()) {
            return values;
        }

        std::cout << "Please enter at least one valid numeric value.\n";
    }
}

int readMenuChoice() {
    int choice = 0;
    if (!(std::cin >> choice)) {
        std::cin.clear();
        choice = 0;
    }
    std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    return choice;
}

void createObject(Laboratory& laboratory, const TerminalView& view) {
    const std::string name = readLine("Object name: ");
    if (name.empty()) {
        view.displayMessage("Object names cannot be empty.");
        return;
    }

    DimensionalObject& object = laboratory.createObject(name, readValues());
    view.displayMessage("Created object.");
    view.displayObjectInformation(object);
}

void inspectCurrentObject(const Laboratory& laboratory, const TerminalView& view) {
    const DimensionalObject* object = laboratory.getCurrentObject();
    if (object == nullptr) {
        view.displayMessage("No current object is available.");
        return;
    }

    view.displayObjectInformation(*object);
}

void saveCurrentObject(const Laboratory& laboratory, const Persistence& persistence, const TerminalView& view) {
    const DimensionalObject* object = laboratory.getCurrentObject();
    if (object == nullptr) {
        view.displayMessage("No current object is available to save.");
        return;
    }

    try {
        const auto savePath = persistence.saveObject(*object);
        view.displayMessage("Saved object to " + savePath.string());
    } catch (const std::exception& error) {
        view.displayMessage(std::string("Save failed: ") + error.what());
    }
}

void loadObject(Laboratory& laboratory, const Persistence& persistence, const TerminalView& view) {
    const std::string path = readLine("Load filename or path: ");
    if (path.empty()) {
        view.displayMessage("Load path cannot be empty.");
        return;
    }

    const auto loaded = persistence.loadObject(path);
    if (!loaded) {
        view.displayMessage("Load failed. Check the path and file format.");
        return;
    }

    DimensionalObject& object = laboratory.addObject(*loaded);
    view.displayMessage("Loaded object and set it as current.");
    view.displayObjectInformation(object);
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
#else
int main(int argc, char* argv[]) {
#endif
    if (argc > 1) {
#ifdef _WIN32
        const bool encrypt = std::wstring(argv[1]) == L"encrypt";
        const bool decrypt = std::wstring(argv[1]) == L"decrypt";
#else
        const bool encrypt = std::string(argv[1]) == "encrypt";
        const bool decrypt = std::string(argv[1]) == "decrypt";
#endif
        if (argc != 4 || (!encrypt && !decrypt)) {
            std::cerr << "Usage: codec_cipher [encrypt|decrypt <input> <output>]\n";
            return 2;
        }
        try {
#ifdef _WIN32
            ConsolePasswordEncoding passwordEncoding(encrypt || isV2Input(argv[2]));
#endif
            SensitivePassword password;
            readPassword("Password: ", password.value());
            if (encrypt) {
                SensitivePassword confirmation;
                readPassword("Confirm password: ", confirmation.value());
                if (password.value() != confirmation.value()) {
                    throw std::runtime_error("Passwords do not match");
                }
                codec_cipher::encryptFile(argv[2], argv[3], password.value());
                std::cout << "Encrypted file.\n";
            } else {
                codec_cipher::decryptFile(argv[2], argv[3], password.value());
                std::cout << "Decrypted file.\n";
            }
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "Error: " << error.what() << '\n';
            return 1;
        }
    }
    Laboratory laboratory;
    Persistence persistence;
    TerminalView view;

    const Node exampleNode("node:origin", "Origin Signal", 1.0, 0);
    const Edge exampleEdge("edge:origin-self",
                           exampleNode.getId(),
                           exampleNode.getId(),
                           "self-reference",
                           1.0);
    view.displayMessage("Network primitive example:");
    view.displayMessage("  " + exampleNode.getSummary());
    view.displayMessage("  " + exampleEdge.getSummary());

    bool running = true;
    while (running) {
        view.renderMenu();
        switch (readMenuChoice()) {
        case 1:
            createObject(laboratory, view);
            break;
        case 2:
            inspectCurrentObject(laboratory, view);
            break;
        case 3:
            saveCurrentObject(laboratory, persistence, view);
            break;
        case 4:
            loadObject(laboratory, persistence, view);
            break;
        case 5:
            view.displayObjectList(laboratory);
            break;
        case 6:
            running = false;
            break;
        default:
            view.displayMessage("Unknown option. Choose 1 through 6.");
            break;
        }
    }

    view.displayMessage("Exiting Codec Cipher.");
    return 0;
}
