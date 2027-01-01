#include "config.h"
#include "mixer_window.h"
#include "pipewire_backend.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QStandardPaths>
#include <cstdio>

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    application.setApplicationName("nice-mixer");
    if (application.arguments().size() > 2) {
        std::fprintf(stderr, "Usage: nice-mixer [configuration.json]\n");
        return 1;
    }

#ifndef Q_OS_LINUX
    QMessageBox::critical(nullptr, "Unsupported platform",
                          "Only the experimental Linux backend is implemented.");
    return 1;
#else
    const QString path = application.arguments().size() == 2
        ? application.arguments().at(1)
        : QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
              .filePath("nice-mixer/mixer.json");
    QString error;
    const auto groups = loadConfig(path, error);
    if (!groups) {
        QMessageBox::critical(nullptr, "Configuration error", error);
        return 1;
    }
    PipeWireBackend backend;
    MixerWindow window(*groups, backend);
    window.show();
    return application.exec();
#endif
}
