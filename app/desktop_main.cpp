#include "DesktopWindow.h"

#include <QApplication>
#include <QMainWindow>

#include <memory>
#include <string>

int main(int argc, char* argv[]) {
    const bool smokeTest = argc == 2 && std::string(argv[1]) == "--smoke-test";
    QApplication app(argc, argv);
    std::unique_ptr<QMainWindow> window(createDesktopWindow());
    if (smokeTest) return 0;
    window->show();
    return app.exec();
}
