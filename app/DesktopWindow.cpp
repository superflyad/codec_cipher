#include "DesktopWindow.h"
#include "FileCipher.h"

#include <QApplication>
#include <QByteArray>
#include <QCloseEvent>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QMetaObject>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <openssl/crypto.h>
#endif

namespace {

void eraseBytes(void* data, std::size_t size) noexcept {
    if (size == 0) return;
#ifdef _WIN32
    SecureZeroMemory(data, size);
#else
    OPENSSL_cleanse(data, size);
#endif
}

class SecurePassword final {
public:
    SecurePassword(const char* data, std::size_t size) : bytes_(data, size) {}
    ~SecurePassword() { erase(); }
    SecurePassword(const SecurePassword&) = delete;
    SecurePassword& operator=(const SecurePassword&) = delete;

    const std::string& value() const noexcept { return bytes_; }
    void erase() noexcept {
        eraseBytes(bytes_.data(), bytes_.size());
        bytes_.clear();
    }

private:
    std::string bytes_;
};

struct ErasePasswordOnExit {
    SecurePassword& password;
    ~ErasePasswordOnExit() { password.erase(); }
};

std::filesystem::path filePath(const QString& value) {
#ifdef _WIN32
    return std::filesystem::path(value.toStdWString());
#else
    const QByteArray bytes = QFile::encodeName(value);
    return std::filesystem::path(std::string(bytes.constData(), bytes.size()));
#endif
}

class MainWindow final : public QMainWindow {
public:
    MainWindow() {
        setWindowTitle("Project Codec Cipher");
        resize(680, 370);

        auto* center = new QWidget(this);
        auto* stack = new QVBoxLayout(center);
        auto* title = new QLabel("Protect and recover any file", center);
        QFont titleFont = title->font();
        titleFont.setPointSize(titleFont.pointSize() + 4);
        titleFont.setBold(true);
        title->setFont(titleFont);
        stack->addWidget(title);
        auto* introduction = new QLabel(
            "Experimental build. Save your password in a password manager and keep a backup of your original file.", center);
        introduction->setWordWrap(true);
        stack->addWidget(introduction);

        operation_ = new QComboBox(center);
        operation_->setObjectName("operation");
        operation_->setAccessibleName("Action");
        operation_->addItems({"Encrypt", "Decrypt"});
        auto* form = new QFormLayout();
        form->addRow("Action", operation_);

        input_ = new QLineEdit(center);
        input_->setObjectName("input");
        input_->setAccessibleName("Input file");
        auto* inputBrowse = new QPushButton("Browse…", center);
        inputBrowse->setAccessibleName("Browse for input file");
        auto* inputRow = new QHBoxLayout();
        inputRow->addWidget(input_);
        inputRow->addWidget(inputBrowse);
        form->addRow("Input file", inputRow);

        output_ = new QLineEdit(center);
        output_->setObjectName("output");
        output_->setAccessibleName("Output file");
        auto* outputBrowse = new QPushButton("Browse…", center);
        outputBrowse->setAccessibleName("Browse for output file");
        auto* outputRow = new QHBoxLayout();
        outputRow->addWidget(output_);
        outputRow->addWidget(outputBrowse);
        form->addRow("Output file", outputRow);

        password_ = new QLineEdit(center);
        password_->setObjectName("password");
        password_->setEchoMode(QLineEdit::Password);
        password_->setAccessibleName("Password");
        password_->setAccessibleDescription("Version 2 uses the exact Unicode characters entered; visually similar characters can differ.");
        password_->setToolTip("Version 2 uses exact Unicode characters. Visually similar characters can differ.");
        generate_ = new QPushButton("Generate", center);
        generate_->setObjectName("generate");
        generate_->setAccessibleName("Generate password");
        generate_->setToolTip("Generate a random 256-bit password");
        generate_->setAccessibleDescription("Create a random password and show it for saving in a password manager.");
        auto* passwordRow = new QHBoxLayout();
        passwordRow->addWidget(password_);
        passwordRow->addWidget(generate_);
        form->addRow("Password", passwordRow);
        confirm_ = new QLineEdit(center);
        confirm_->setObjectName("confirm");
        confirm_->setEchoMode(QLineEdit::Password);
        confirm_->setAccessibleName("Confirm password");
        confirmLabel_ = new QLabel("Confirm password", center);
        form->addRow(confirmLabel_, confirm_);
        stack->addLayout(form);

        status_ = new QLabel("Ready", center);
        status_->setObjectName("status");
        status_->setAccessibleName("Operation status");
        status_->setWordWrap(true);
        stack->addWidget(status_);
        activity_ = new QProgressBar(center);
        activity_->setObjectName("activity");
        activity_->setAccessibleName("File operation progress");
        activity_->setRange(0, 1000);
        activity_->hide();
        stack->addWidget(activity_);
        run_ = new QPushButton("Encrypt file", center);
        run_->setObjectName("run");
        run_->setAccessibleName("Encrypt file");
        cancel_ = new QPushButton("Cancel", center);
        cancel_->setObjectName("cancel");
        cancel_->setAccessibleName("Cancel file operation");
        cancel_->setEnabled(false);
        auto* actions = new QHBoxLayout();
        actions->addWidget(run_);
        actions->addWidget(cancel_);
        stack->addLayout(actions);
        setCentralWidget(center);

        for (QPushButton* button : {inputBrowse, outputBrowse, generate_, run_, cancel_}) {
            button->setFocusPolicy(Qt::StrongFocus);
        }
        QWidget::setTabOrder({operation_, input_, inputBrowse, output_, outputBrowse,
                              password_, generate_, confirm_, run_, cancel_});

        connect(operation_, &QComboBox::currentIndexChanged, this, [this](int index) {
            const bool encrypt = index == 0;
            confirm_->setVisible(encrypt);
            confirmLabel_->setVisible(encrypt);
            generate_->setVisible(encrypt);
            run_->setText(encrypt ? "Encrypt file" : "Decrypt file");
            run_->setAccessibleName(encrypt ? "Encrypt file" : "Decrypt file");
        });
        connect(generate_, &QPushButton::clicked, this, [this] {
            std::string generated = codec_cipher::generatePassword();
            QString candidate = QString::fromStdString(generated);
            eraseBytes(generated.data(), generated.size());
            generated.clear();
            QDialog dialog(this);
            dialog.setWindowTitle("Save generated password");
            auto* layout = new QVBoxLayout(&dialog);
            auto* explanation = new QLabel(
                "Save this password in your password manager before encrypting."
                " If you lose it, the file cannot be recovered.", &dialog);
            explanation->setWordWrap(true);
            layout->addWidget(explanation);
            auto* visible = new QLineEdit(candidate, &dialog);
            visible->setReadOnly(true);
            visible->setAccessibleName("Generated password to save");
            layout->addWidget(visible);
            auto* saved = new QCheckBox("I have saved this password", &dialog);
            layout->addWidget(saved);
            auto* buttons = new QDialogButtonBox(
                QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
            buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
            connect(saved, &QCheckBox::toggled, buttons->button(QDialogButtonBox::Ok),
                    &QPushButton::setEnabled);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            layout->addWidget(buttons);
            dialog.resize(580, dialog.sizeHint().height());
            if (dialog.exec() == QDialog::Accepted) {
                password_->setText(candidate);
                confirm_->setText(candidate);
            }
            visible->setText({});
            eraseBytes(candidate.data(), static_cast<std::size_t>(candidate.size()) * sizeof(QChar));
            candidate.clear();
        });
        connect(inputBrowse, &QPushButton::clicked, this, [this] {
            const QString chosen = QFileDialog::getOpenFileName(this, "Choose input file");
            if (!chosen.isEmpty()) {
                input_->setText(chosen);
                if (output_->text().isEmpty()) {
                    output_->setText(operation_->currentIndex() == 0 ? chosen + ".ccf" : chosen + ".recovered");
                }
            }
        });
        connect(outputBrowse, &QPushButton::clicked, this, [this] {
            const QString chosen = QFileDialog::getSaveFileName(this, "Choose output file");
            if (!chosen.isEmpty()) output_->setText(chosen);
        });
        connect(run_, &QPushButton::clicked, this, [this] { start(); });
        connect(cancel_, &QPushButton::clicked, this, [this] {
            if (cancellation_) {
                cancellation_->store(true);
                cancel_->setEnabled(false);
                status_->setText("Cancelling…");
            }
        });
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        if (busy_) {
            event->ignore();
            QMessageBox::information(this, "File operation in progress",
                                     "Wait for the current file operation to finish before closing.");
        } else {
            QMainWindow::closeEvent(event);
        }
    }

private:
    void start() {
        const QString inputText = input_->text();
        const QString outputText = output_->text();
        const bool encrypt = operation_->currentIndex() == 0;
        if (inputText.isEmpty() || outputText.isEmpty() || password_->text().isEmpty()) {
            QMessageBox::warning(this, "Missing information", "Choose input and output files and enter a password.");
            return;
        }
        if (encrypt && password_->text() != confirm_->text()) {
            QMessageBox::warning(this, "Passwords differ", "The two passwords do not match.");
            return;
        }
        if (!QFileInfo::exists(inputText)) {
            QMessageBox::warning(this, "Input missing", "The input file does not exist.");
            return;
        }
        if (!encrypt) {
            QFile inputFile(inputText);
            if (inputFile.open(QIODevice::ReadOnly) &&
                inputFile.read(8) == QByteArray("CCFILE1\0", 8)) {
                for (const QChar character : password_->text()) {
                    if (character.unicode() > 0x7f) {
                        QMessageBox::warning(this, "Version 1 password encoding",
                                             "This desktop app accepts ASCII passwords for legacy v1 files."
                                             " Use the original command-line environment for a legacy non-ASCII password.");
                        return;
                    }
                }
            }
        }
        if (QFileInfo::exists(outputText)) {
            QMessageBox::warning(this, "Output exists", "Choose a new output filename. Existing files are never replaced.");
            return;
        }

        const std::filesystem::path inputPath = filePath(inputText);
        const std::filesystem::path outputPath = filePath(outputText);
        QString passwordText = password_->text();
        QByteArray passwordBytes = passwordText.toUtf8();
        const auto secret = std::make_shared<SecurePassword>(
            passwordBytes.constData(), static_cast<std::size_t>(passwordBytes.size()));
        password_->setText({});
        confirm_->setText({});
        eraseBytes(passwordBytes.data(), static_cast<std::size_t>(passwordBytes.size()));
        passwordBytes.clear();
        eraseBytes(passwordText.data(), static_cast<std::size_t>(passwordText.size()) * sizeof(QChar));
        passwordText.clear();
        busy_ = true;
        cancellation_ = std::make_shared<std::atomic_bool>(false);
        const auto cancellation = cancellation_;
        run_->setEnabled(false);
        generate_->setEnabled(false);
        cancel_->setEnabled(true);
        activity_->setValue(0);
        activity_->show();
        status_->setText(encrypt ? "Encrypting…" : "Decrypting…");

        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, encrypt] {
            const QString error = watcher->result();
            watcher->deleteLater();
            busy_ = false;
            cancellation_.reset();
            run_->setEnabled(true);
            generate_->setEnabled(true);
            cancel_->setEnabled(false);
            activity_->hide();
            if (error.isEmpty()) {
                status_->setText(encrypt ? "Encryption complete." : "Decryption complete.");
                QMessageBox::information(this, "Complete", status_->text());
            } else if (error == "Operation cancelled") {
                status_->setText("Cancelled. No output file was saved.");
                QMessageBox::information(this, "Cancelled", status_->text());
            } else {
                status_->setText(error);
                QMessageBox::critical(this, "File operation failed", error);
            }
        });
        watcher->setFuture(QtConcurrent::run([this, inputPath, outputPath, secret,
                                              encrypt, cancellation]() -> QString {
            ErasePasswordOnExit erase{*secret};
            try {
                codec_cipher::FileOperationOptions options;
                options.cancel = cancellation.get();
                options.progress = [this, cancellation](std::uint64_t done, std::uint64_t total) {
                    QMetaObject::invokeMethod(this, [this, cancellation, done, total] {
                        if (cancellation_ != cancellation) return;
                        const auto value = total == 0 ? 1000 :
                            static_cast<int>(std::min<std::uint64_t>(1000, done * 1000 / total));
                        activity_->setValue(value);
                    }, Qt::QueuedConnection);
                };
                if (encrypt) codec_cipher::encryptFile(inputPath, outputPath, secret->value(), options);
                else codec_cipher::decryptFile(inputPath, outputPath, secret->value(), options);
                return {};
            } catch (const std::exception& error) {
                return QString::fromUtf8(error.what());
            }
        }));
    }

    QComboBox* operation_ = nullptr;
    QLineEdit* input_ = nullptr;
    QLineEdit* output_ = nullptr;
    QLineEdit* password_ = nullptr;
    QPushButton* generate_ = nullptr;
    QLineEdit* confirm_ = nullptr;
    QLabel* confirmLabel_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* activity_ = nullptr;
    QPushButton* run_ = nullptr;
    QPushButton* cancel_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancellation_;
    bool busy_ = false;
};

} // namespace

QMainWindow* createDesktopWindow() {
    return new MainWindow;
}
