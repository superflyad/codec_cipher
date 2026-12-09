#include "DesktopWindow.h"
#include "FileCipher.h"

#include <QApplication>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QMainWindow>
#include <QTemporaryDir>

#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

std::filesystem::path nativePath(const QString& path) {
    const QByteArray bytes = path.toUtf8();
    return std::filesystem::u8path(bytes.constData(), bytes.constData() + bytes.size());
}

void verifyInstalledCipher() {
    QTemporaryDir workspace;
    if (!workspace.isValid()) throw std::runtime_error("Could not create self-test workspace");
    const QDir directory(workspace.path());
    const QString input = directory.filePath("source.bin");
    const QString encrypted = directory.filePath("encrypted.ccf");
    const QString recovered = directory.filePath("recovered.bin");
    const QString tampered = directory.filePath("tampered.ccf");
    const QString rejected = directory.filePath("rejected.bin");

    QByteArray original(1024 * 1024 + 31, 0);
    for (qsizetype i = 0; i < original.size(); ++i) {
        original[i] = static_cast<char>((i * 131 + 17) & 0xff);
    }
    QFile source(input);
    if (!source.open(QIODevice::WriteOnly) || source.write(original) != original.size()) {
        throw std::runtime_error("Could not write self-test source");
    }
    source.close();

    const std::string password = u8"mémoire 水 2026";
    codec_cipher::encryptFile(nativePath(input), nativePath(encrypted), password);
    codec_cipher::decryptFile(nativePath(encrypted), nativePath(recovered), password);
    QFile result(recovered);
    if (!result.open(QIODevice::ReadOnly) || result.readAll() != original) {
        throw std::runtime_error("Installed app did not recover the original bytes");
    }
    result.close();

    QFile ciphertext(encrypted);
    if (!ciphertext.open(QIODevice::ReadOnly)) {
        throw std::runtime_error("Could not read self-test ciphertext");
    }
    QByteArray altered = ciphertext.readAll();
    ciphertext.close();
    if (altered.isEmpty()) throw std::runtime_error("Self-test ciphertext is empty");
    const qsizetype finalByte = altered.size() - 1;
    altered[finalByte] = static_cast<char>(altered.at(finalByte) ^ 1);
    QFile damaged(tampered);
    if (!damaged.open(QIODevice::WriteOnly) || damaged.write(altered) != altered.size()) {
        throw std::runtime_error("Could not write self-test tampering case");
    }
    damaged.close();
    bool refused = false;
    try {
        codec_cipher::decryptFile(nativePath(tampered), nativePath(rejected), password);
    } catch (const std::exception&) {
        refused = true;
    }
    if (!refused || QFile::exists(rejected) ||
        !directory.entryList({"rejected.bin.tmp.*"}, QDir::Files).isEmpty()) {
        throw std::runtime_error("Installed app accepted tampering or left plaintext output");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const bool smokeTest = argc == 2 && std::string(argv[1]) == "--smoke-test";
    const bool selfTest = argc == 2 && std::string(argv[1]) == "--self-test";
    QApplication app(argc, argv);
    std::unique_ptr<QMainWindow> window(createDesktopWindow());
    if (smokeTest) return 0;
    if (selfTest) {
        try {
            verifyInstalledCipher();
            std::cout << "Installed app encryption, recovery, and tamper checks passed\n";
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "Installed app self-test failed: " << error.what() << '\n';
            return 1;
        }
    }
    window->show();
    return app.exec();
}
