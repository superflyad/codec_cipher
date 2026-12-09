#include "DesktopWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <array>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool waitUntil(const std::function<bool()>& condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        if (condition()) return true;
        QThread::msleep(10);
    }
    return condition();
}

void sendTab(Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QWidget* focused = QApplication::focusWidget();
    require(focused != nullptr, "No widget has keyboard focus");
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Tab, modifiers);
    QApplication::sendEvent(focused, &press);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Tab, modifiers);
    QApplication::sendEvent(focused, &release);
    QCoreApplication::processEvents();
}

struct RestoreDirectory {
    QString original = QDir::currentPath();
    ~RestoreDirectory() { QDir::setCurrent(original); }
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    try {
        QTemporaryDir workspace;
        require(workspace.isValid(), "Could not create UI test workspace");
        RestoreDirectory restoreDirectory;
        require(QDir::setCurrent(workspace.path()), "Could not enter UI test workspace");

        QByteArray original(1024 * 1024 + 31, 0);
        for (qsizetype i = 0; i < original.size(); ++i) {
            original[i] = static_cast<char>((i * 131 + 17) & 0xff);
        }
        QFile source("  source.bin");
        require(source.open(QIODevice::WriteOnly), "Could not create UI test source");
        require(source.write(original) == original.size(), "Could not write UI test source");
        source.close();

        QMainWindow* window = createDesktopWindow();
        window->show();
        auto* operation = window->findChild<QComboBox*>("operation");
        auto* input = window->findChild<QLineEdit*>("input");
        auto* output = window->findChild<QLineEdit*>("output");
        auto* password = window->findChild<QLineEdit*>("password");
        auto* confirm = window->findChild<QLineEdit*>("confirm");
        auto* generate = window->findChild<QPushButton*>("generate");
        auto* run = window->findChild<QPushButton*>("run");
        auto* cancel = window->findChild<QPushButton*>("cancel");
        auto* status = window->findChild<QLabel*>("status");
        auto* activity = window->findChild<QProgressBar*>("activity");
        require(operation && input && output && password && confirm && generate && run && cancel && status && activity,
                "Desktop controls are missing");
        require(operation->accessibleName() == "Action" &&
                input->accessibleName() == "Input file" &&
                output->accessibleName() == "Output file" &&
                password->accessibleName() == "Password" &&
                confirm->accessibleName() == "Confirm password" &&
                generate->accessibleName() == "Generate password" &&
                run->accessibleName() == "Encrypt file" &&
                cancel->accessibleName() == "Cancel file operation" &&
                status->accessibleName() == "Operation status" &&
                activity->accessibleName() == "File operation progress",
                "A desktop control is missing its accessible name");
        QPushButton* inputBrowse = nullptr;
        QPushButton* outputBrowse = nullptr;
        for (auto* button : window->findChildren<QPushButton*>()) {
            if (button->accessibleName() == "Browse for input file") inputBrowse = button;
            if (button->accessibleName() == "Browse for output file") outputBrowse = button;
        }
        require(inputBrowse && outputBrowse,
                "The file browse buttons are indistinguishable to accessibility tools");
        window->activateWindow();
        operation->setFocus(Qt::TabFocusReason);
        QCoreApplication::processEvents();
        require(QApplication::focusWidget() == operation, "Action did not receive keyboard focus");
        for (QWidget* next : std::array<QWidget*, 8>{input, inputBrowse, output,
                                                     outputBrowse, password, generate,
                                                     confirm, run}) {
            sendTab();
            require(QApplication::focusWidget() == next,
                    "Tab did not follow the file form's visual order");
        }
        sendTab(Qt::ShiftModifier);
        require(QApplication::focusWidget() == confirm,
                "Shift+Tab did not return to password confirmation");
        operation->setCurrentIndex(1);
        require(run->accessibleName() == "Decrypt file", "Decrypt action has the wrong accessible name");
        password->setFocus(Qt::TabFocusReason);
        sendTab();
        require(QApplication::focusWidget() == run,
                "Decrypt tab order did not skip hidden encryption controls");
        operation->setCurrentIndex(0);
        require(run->accessibleName() == "Encrypt file", "Encrypt action has the wrong accessible name");

        const auto generatedPasswordDialog = []() -> QDialog* {
            for (QWidget* topLevel : QApplication::topLevelWidgets()) {
                auto* dialog = qobject_cast<QDialog*>(topLevel);
                if (dialog && dialog->isVisible() &&
                    dialog->windowTitle() == "Save generated password") return dialog;
            }
            return nullptr;
        };
        bool cancelledGenerator = false;
        QTimer cancelGeneratedDialog;
        QObject::connect(&cancelGeneratedDialog, &QTimer::timeout, [&] {
            if (auto* dialog = generatedPasswordDialog()) {
                cancelGeneratedDialog.stop();
                cancelledGenerator = true;
                dialog->reject();
            }
        });
        cancelGeneratedDialog.start(10);
        generate->click();
        cancelGeneratedDialog.stop();
        require(cancelledGenerator && password->text().isEmpty() && confirm->text().isEmpty(),
                "Cancelling generated-password dialog filled password fields");

        bool acceptedGenerator = false;
        QTimer acceptGeneratedDialog;
        QObject::connect(&acceptGeneratedDialog, &QTimer::timeout, [&] {
            auto* dialog = generatedPasswordDialog();
            if (!dialog) return;
            acceptGeneratedDialog.stop();
            auto* visible = dialog->findChild<QLineEdit*>();
            auto* saved = dialog->findChild<QCheckBox*>();
            auto* buttons = dialog->findChild<QDialogButtonBox*>();
            if (!visible || !saved || !buttons) { dialog->reject(); return; }
            auto* ok = buttons->button(QDialogButtonBox::Ok);
            if (!ok || !visible->isReadOnly() || visible->text().size() != 64 ||
                saved->isChecked() || ok->isEnabled()) { dialog->reject(); return; }
            for (QChar character : visible->text()) {
                if (!QStringLiteral("0123456789abcdef").contains(character)) {
                    dialog->reject();
                    return;
                }
            }
            saved->setChecked(true);
            if (!ok->isEnabled()) { dialog->reject(); return; }
            acceptedGenerator = true;
            ok->click();
        });
        acceptGeneratedDialog.start(10);
        generate->click();
        acceptGeneratedDialog.stop();
        require(acceptedGenerator && password->text().size() == 64 &&
                password->text() == confirm->text(),
                "Generated password was not confirmed and copied to both fields");
        password->clear();
        confirm->clear();

        bool sawPartialProgress = false;
        QObject::connect(activity, &QProgressBar::valueChanged, [&](int value) {
            if (value > 0 && value < 1000) sawPartialProgress = true;
        });

        int completeDialogs = 0;
        int errorDialogs = 0;
        bool sawMismatchWarning = false;
        bool sawOutputWarning = false;
        QTimer dismissDialogs;
        QObject::connect(&dismissDialogs, &QTimer::timeout, [&] {
            for (QWidget* topLevel : QApplication::topLevelWidgets()) {
                auto* dialog = qobject_cast<QMessageBox*>(topLevel);
                if (!dialog || !dialog->isVisible()) continue;
                if (dialog->icon() == QMessageBox::Information) ++completeDialogs;
                if (dialog->icon() == QMessageBox::Critical) ++errorDialogs;
                if (dialog->text().contains("passwords do not match")) sawMismatchWarning = true;
                if (dialog->text().contains("Existing files are never replaced")) sawOutputWarning = true;
                dialog->accept();
            }
        });
        dismissDialogs.start(10);

        const QString unicodePassword = QString::fromUtf8("mémoire 水 2026");
        input->setText("  source.bin");
        output->setText("  encrypted.ccf");
        password->insert(unicodePassword);
        confirm->insert("different password");
        run->click();
        require(sawMismatchWarning && !QFile::exists("  encrypted.ccf"),
                "Desktop accepted mismatched encryption passwords");
        confirm->setText({});
        confirm->insert(unicodePassword);
        run->click();
        require(waitUntil([&] { return status->text() == "Encryption complete." && run->isEnabled(); }, 30000),
                "Desktop encryption did not complete");
        require(password->text().isEmpty() && confirm->text().isEmpty(),
                "Desktop retained the password in its fields");
        password->undo();
        confirm->undo();
        require(password->text().isEmpty() && confirm->text().isEmpty() &&
                !password->isUndoAvailable() && !confirm->isUndoAvailable(),
                "Desktop password fields retained an undoable secret");
        require(sawPartialProgress, "Desktop did not show partial file progress");
        require(!activity->isVisible(), "Desktop progress bar remained visible");
        QFile encrypted("  encrypted.ccf");
        require(encrypted.open(QIODevice::ReadOnly), "Desktop did not create encrypted output");
        require(encrypted.read(8) == QByteArray("CCFILE2\0", 8), "Desktop did not write v2 format");
        encrypted.seek(0);
        const QByteArray originalCiphertext = encrypted.readAll();
        encrypted.close();
        password->setText(unicodePassword);
        confirm->setText(unicodePassword);
        run->click();
        require(sawOutputWarning,
                "Desktop did not reject an existing output");
        require(encrypted.open(QIODevice::ReadOnly) && encrypted.readAll() == originalCiphertext,
                "Desktop changed an existing encrypted file");
        encrypted.close();

        operation->setCurrentIndex(1);
        input->setText("  encrypted.ccf");
        output->setText("  recovered.bin");
        password->setText(unicodePassword);
        run->click();
        require(waitUntil([&] { return status->text() == "Decryption complete." && run->isEnabled(); }, 30000),
                "Desktop decryption did not complete");
        password->undo();
        require(password->text().isEmpty() && !password->isUndoAvailable(),
                "Desktop decryption password remained in undo history");
        QFile recovered("  recovered.bin");
        require(recovered.open(QIODevice::ReadOnly), "Desktop did not create recovered output");
        require(recovered.readAll() == original, "Desktop recovered different bytes");
        recovered.close();
        require(completeDialogs == 2, "Desktop did not confirm both completed operations");

        output->setText("  wrong-password.bin");
        password->setText("wrong password");
        run->click();
        require(waitUntil([&] { return errorDialogs == 1 && run->isEnabled(); }, 30000),
                "Desktop did not report wrong-password failure");
        require(!QFile::exists("  wrong-password.bin"),
                "Desktop created plaintext output with a wrong password");

        QByteArray damagedCiphertext = originalCiphertext;
        const qsizetype lastByte = damagedCiphertext.size() - 1;
        damagedCiphertext[lastByte] = static_cast<char>(damagedCiphertext.at(lastByte) ^ 1);
        QFile damaged("  damaged.ccf");
        require(damaged.open(QIODevice::WriteOnly) &&
                damaged.write(damagedCiphertext) == damagedCiphertext.size(),
                "Could not create a damaged UI test file");
        damaged.close();
        input->setText("  damaged.ccf");
        output->setText("  damaged-output.bin");
        password->setText(unicodePassword);
        run->click();
        require(waitUntil([&] { return errorDialogs == 2 && run->isEnabled(); }, 30000),
                "Desktop did not report a damaged authentication tag");
        require(!QFile::exists("  damaged-output.bin") &&
                QDir().entryList({"  damaged-output.bin.tmp.*"}, QDir::Files).isEmpty(),
                "Desktop saved plaintext after a damaged authentication tag");

        operation->setCurrentIndex(0);
        input->setText("  source.bin");
        output->setText("missing-directory/output.ccf");
        password->setText(unicodePassword);
        confirm->setText(unicodePassword);
        run->click();
        require(waitUntil([&] { return errorDialogs == 3 && run->isEnabled(); }, 30000),
                "Desktop did not report an invalid output directory");
        require(!QDir("missing-directory").exists() &&
                !QFile::exists("missing-directory/output.ccf"),
                "Desktop created output in an invalid directory");

        input->setText("  source.bin");
        output->setText("  cancelled.ccf");
        password->setText(unicodePassword);
        confirm->setText(unicodePassword);
        run->click();
        require(cancel->isEnabled(), "Desktop cancellation was not available during work");
        cancel->click();
        require(waitUntil([&] {
            return status->text() == "Cancelled. No output file was saved." && run->isEnabled();
        }, 30000), "Desktop did not complete cancellation");
        require(!QFile::exists("  cancelled.ccf"), "Cancelled desktop operation saved output");
        require(QDir().entryList({"  cancelled.ccf.tmp.*"}, QDir::Files).isEmpty(),
                "Cancelled desktop operation left a temporary file");

        dismissDialogs.stop();
        window->close();
        delete window;
        std::cout << "Desktop UI round trip, progress, rejection, and cancellation passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
