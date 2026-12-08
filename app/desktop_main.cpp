#include "FileCipher.h"

#include <QApplication>
#include <QByteArray>
#include <QCloseEvent>
#include <QComboBox>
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
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <string>

namespace {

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
        resize(620, 340);

        auto* center = new QWidget(this);
        auto* stack = new QVBoxLayout(center);
        auto* title = new QLabel("Protect and recover any file", center);
        QFont titleFont = title->font();
        titleFont.setPointSize(titleFont.pointSize() + 4);
        titleFont.setBold(true);
        title->setFont(titleFont);
        stack->addWidget(title);
        stack->addWidget(new QLabel(
            "Experimental build. Use a password manager generated secret and keep a backup of your original file.", center));

        operation_ = new QComboBox(center);
        operation_->addItems({"Encrypt", "Decrypt"});
        auto* form = new QFormLayout();
        form->addRow("Action", operation_);

        input_ = new QLineEdit(center);
        input_->setAccessibleName("Input file");
        auto* inputBrowse = new QPushButton("Browse…", center);
        auto* inputRow = new QHBoxLayout();
        inputRow->addWidget(input_);
        inputRow->addWidget(inputBrowse);
        form->addRow("Input file", inputRow);

        output_ = new QLineEdit(center);
        output_->setAccessibleName("Output file");
        auto* outputBrowse = new QPushButton("Browse…", center);
        auto* outputRow = new QHBoxLayout();
        outputRow->addWidget(output_);
        outputRow->addWidget(outputBrowse);
        form->addRow("Output file", outputRow);

        password_ = new QLineEdit(center);
        password_->setEchoMode(QLineEdit::Password);
        password_->setAccessibleName("Password");
        form->addRow("Password", password_);
        confirm_ = new QLineEdit(center);
        confirm_->setEchoMode(QLineEdit::Password);
        confirm_->setAccessibleName("Confirm password");
        confirmLabel_ = new QLabel("Confirm password", center);
        form->addRow(confirmLabel_, confirm_);
        stack->addLayout(form);

        status_ = new QLabel("Ready", center);
        status_->setWordWrap(true);
        stack->addWidget(status_);
        activity_ = new QProgressBar(center);
        activity_->setRange(0, 0);
        activity_->hide();
        stack->addWidget(activity_);
        run_ = new QPushButton("Encrypt file", center);
        stack->addWidget(run_);
        setCentralWidget(center);

        connect(operation_, &QComboBox::currentIndexChanged, this, [this](int index) {
            const bool encrypt = index == 0;
            confirm_->setVisible(encrypt);
            confirmLabel_->setVisible(encrypt);
            run_->setText(encrypt ? "Encrypt file" : "Decrypt file");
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
        const QString inputText = input_->text().trimmed();
        const QString outputText = output_->text().trimmed();
        const QString passwordText = password_->text();
        const bool encrypt = operation_->currentIndex() == 0;
        if (inputText.isEmpty() || outputText.isEmpty() || passwordText.isEmpty()) {
            QMessageBox::warning(this, "Missing information", "Choose input and output files and enter a password.");
            return;
        }
        if (encrypt && passwordText != confirm_->text()) {
            QMessageBox::warning(this, "Passwords differ", "The two passwords do not match.");
            return;
        }
        for (const QChar character : passwordText) {
            if (character.unicode() > 0x7f) {
                QMessageBox::warning(this, "Password encoding",
                                     "Version 1 accepts ASCII passwords only so files work across platforms.");
                return;
            }
        }
        if (!QFileInfo::exists(inputText)) {
            QMessageBox::warning(this, "Input missing", "The input file does not exist.");
            return;
        }
        if (QFileInfo::exists(outputText)) {
            QMessageBox::warning(this, "Output exists", "Choose a new output filename. Existing files are never replaced.");
            return;
        }

        const std::filesystem::path inputPath = filePath(inputText);
        const std::filesystem::path outputPath = filePath(outputText);
        const QByteArray passwordBytes = passwordText.toUtf8();
        const std::string password(passwordBytes.constData(), passwordBytes.size());
        password_->clear();
        confirm_->clear();
        busy_ = true;
        run_->setEnabled(false);
        activity_->show();
        status_->setText(encrypt ? "Encrypting…" : "Decrypting…");

        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, encrypt] {
            const QString error = watcher->result();
            watcher->deleteLater();
            busy_ = false;
            run_->setEnabled(true);
            activity_->hide();
            if (error.isEmpty()) {
                status_->setText(encrypt ? "Encryption complete." : "Decryption complete.");
                QMessageBox::information(this, "Complete", status_->text());
            } else {
                status_->setText(error);
                QMessageBox::critical(this, "File operation failed", error);
            }
        });
        watcher->setFuture(QtConcurrent::run([inputPath, outputPath, password, encrypt]() -> QString {
            try {
                if (encrypt) codec_cipher::encryptFile(inputPath, outputPath, password);
                else codec_cipher::decryptFile(inputPath, outputPath, password);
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
    QLineEdit* confirm_ = nullptr;
    QLabel* confirmLabel_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* activity_ = nullptr;
    QPushButton* run_ = nullptr;
    bool busy_ = false;
};

} // namespace

int main(int argc, char* argv[]) {
    const bool smokeTest = argc == 2 && std::string(argv[1]) == "--smoke-test";
    QApplication app(argc, argv);
    MainWindow window;
    if (smokeTest) return 0;
    window.show();
    return app.exec();
}
