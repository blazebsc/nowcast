// main — single-instance via the local API, then Application::run().
// --screenshot-settings <file.png> [panel] renders the settings window offscreen.
// --resource-check prints bundled resource availability (dev/CI).
#include "application.h"
#include "local_api.h"
#include <QImageReader>
#include <QFile>
#include <QImage>
#include <cstdio>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (QString(argv[i]) == "--version") {
            std::printf("%s %s\n", brand::kName, brand::kVersion);
            return 0;
        }
        if (QString(argv[i]) == "--resource-check") {
            QCoreApplication app(argc, argv);
            for (const char* res : {":/icons/check.png", ":/icons/chevron-down.png",
                                    ":/icons/chevron-up.png", ":/icons/tray-active.png",
                                    ":/icons/tray-idle.png", ":/icons/tray-off.png",
                                    ":/icons/icon-welcome.png", ":/icons/icon-discord-a.png",
                                    ":/icons/app-icon.png", ":/icons/switch-on.png"}) {
                QImageReader r(res);
                QImage img = r.read();
                printf("%-34s exists=%d read=%d %dx%d\n", res,
                       QFile::exists(res), !img.isNull(), img.width(), img.height());
            }
            printf("%-34s exists=%d\n", ":/presets/preset-filters.json",
                   QFile::exists(":/presets/preset-filters.json"));
            return 0;
        }
    }
    // screenshot mode (CI/dev): render the settings dialog offscreen
    for (int i = 1; i < argc; ++i) {
        if (QString(argv[i]) == "--screenshot-settings" && i + 1 < argc) {
            qputenv("QT_QPA_PLATFORM", "offscreen");
            Application app(argc, argv);
            if (i + 2 < argc) app.open_settings_category(argv[i + 2]);
            else app.open_settings_q();
            // let the dialog show
            QEventLoop loop;
            QTimer::singleShot(1400, &loop, &QEventLoop::quit);   // let covers fetch
            loop.exec();
            QWidget* dialog = nullptr;
            for (QWidget* widget : QApplication::allWidgets())
                if (qobject_cast<SettingsWindow*>(widget)) dialog = widget;
            if (dialog) {
                const QPixmap pm = dialog->grab();
                pm.save(QString(argv[i + 1]));
                fprintf(stderr, "[screenshot] saved %s (%dx%d)\n", argv[i + 1],
                        pm.width(), pm.height());
            } else {
                fprintf(stderr, "[screenshot] no settings dialog found\n");
                return 1;
            }
            return 0;
        }
    }

    // single instance: open settings in the running app and exit
    if (const std::optional<int> port = local_api::Server::existing_port();
        port && local_api::Server::ping_existing(*port)) {
        local_api::Server::ask_existing_to_open_settings(*port);
        fprintf(stderr, "Opening existing app instance, exiting\n");
        return 0;
    }

    Application app(argc, argv);
    return app.run();
}
