// GCP-USB-TOOLS — the premium QML interface on macOS and Windows, the same
// pages as the Linux edition, driven by the native DesktopBackend.
// Developed by Bruno Albertini | Gestão Cultural Pro.

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <cstring>
#include <cstdio>

#include "aiassistant.h"
#include "desktopbackend.h"
#include "desktopfilepicker.h"
#include "efimanager.h"
#include "hackmatch.h"
#include "hardwarereport.h"
#include "operations.h"
#include "theme.h"
#include "translator.h"
#include "updater.h"

int main(int argc, char *argv[]) {
    // The elevated helper runs the privileged disk job and exits (no window).
    if (argc == 3 && std::strcmp(argv[1], "--disk-job") == 0) {
        QCoreApplication helperApp(argc, argv);
        return DesktopStorage::helper(helperApp.arguments().at(2));
    }
    if (argc > 1 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "--help") == 0)) {
        std::puts("gcp-usb-tools 1.3.2 — Bruno Albertini | Gestão Cultural Pro");
        return 0;
    }

    QApplication app(argc, argv);
    app.setApplicationName("gcp-usb-tools");
    app.setApplicationVersion("1.3.2");
    app.setOrganizationName("Gestão Cultural Pro");
    app.setWindowIcon(QIcon(":/gcp-usb-tools.svg"));

    // A self-check for CI/packaging: the database must be present and parse.
    if (app.arguments().contains("--check-installation")) {
        return HackMatch::database().value("intelCpu").toList().isEmpty() ? 1 : 0;
    }

    QQuickStyle::setStyle("Material");

    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appData);
    Translator translator({}, ":/i18n", appData + "/language");
    app.installTranslator(&translator);

    DesktopTheme theme;
    DesktopFilePicker picker;
    DesktopBackend backend(&picker);
    EfiManager efi(&picker);
    Updater updater(app.applicationVersion());
    AiAssistant ai;
    QObject::connect(&backend, &DesktopBackend::efiMounted, &efi,
                     [&efi](const QString &mountpoint) { efi.open(mountpoint); });

    // Open an image passed on the command line (file-association / drag-in).
    for (const QString &argument : app.arguments().mid(1))
        if (!argument.startsWith("--") && QFileInfo(argument).isFile())
            backend.setImagePath(QFileInfo(argument).absoluteFilePath());

    HardwareReport hardware(&picker);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("hardwareReport", &hardware);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &DesktopBackend::stateChanged);
    QObject::connect(&translator, &Translator::changed, &efi, &EfiManager::changed);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("efi", &efi);
    engine.rootContext()->setContextProperty("updater", &updater);
    engine.rootContext()->setContextProperty("ai", &ai);
    engine.rootContext()->setContextProperty("appVersion", app.applicationVersion());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // Developer/QA: grab the window to a PNG and quit (used to verify the UI
    // without a display). Set GCP_SHOT=/path/to.png and optionally GCP_SHOT_PAGE.
    if (const QString shot = qEnvironmentVariable("GCP_SHOT"); !shot.isEmpty()) {
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            if (const QString page = qEnvironmentVariable("GCP_SHOT_PAGE"); !page.isEmpty())
                window->setProperty("page", page.toInt());
            QTimer::singleShot(1200, &app, [window, shot] {
                window->grabWindow().save(shot);
                QCoreApplication::quit();
            });
        }
    } else {
        // Quietly check for a newer release a moment after launch.
        QTimer::singleShot(2500, &updater, &Updater::checkOnStartup);
    }

    return app.exec();
}
