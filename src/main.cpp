// GCP-USB-TOOLS — writes boot images, formats drives, builds macOS
// (OpenCore) sticks and edits OpenCore EFI folders, for Omarchy.
// Developed by Bruno Albertini | Gestão Cultural Pro.

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <cstring>

#include "aiassistant.h"
#include "backend.h"
#include "efibuild.h"
#include "efimanager.h"
#include "hackmatch.h"
#include "hardwarereport.h"
#include "helper.h"
#include "hwscan.h"
#include "macosdownload.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"
#include "updater.h"

int main(int argc, char *argv[]) {
    // The root helper runs without a display, so it must be told apart
    // before QGuiApplication, which aborts when there is none.
    if (argc > 1 && std::strcmp(argv[1], "--helper") == 0) {
        QCoreApplication app(argc, argv);
        return Helper::run(app.arguments().mid(2));
    }
    if (argc > 1 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "--help") == 0)) {
        // Keep this version in step with setApplicationVersion below.
        std::puts("gcp-usb-tools 1.3.2 — Bruno Albertini | Gestão Cultural Pro\n"
                  "Usage: gcp-usb-tools [--write | --mount | --extract | --hash] [image]\n"
                  "  --write       open the image on the Write page\n"
                  "  --mount       mount the image read-only and open it in Files\n"
                  "  --extract     extract everything in the image to a folder\n"
                  "  --hash        calculate the image's SHA-256\n"
                  "  --build-efi DIR  scan this computer and build an OpenCore EFI into DIR");
        return 0;
    }
    // Lists the macOS installers Apple offers, newest first.
    if (argc > 1 && std::strcmp(argv[1], "--macos-list") == 0) {
        QCoreApplication app(argc, argv);
        std::atomic_bool cancelled{false};
        const QList<MacosDownload::Release> list = MacosDownload::catalog(cancelled);
        if (list.isEmpty()) {
            std::fputs("gcp-usb-tools: could not read Apple's catalog\n", stderr);
            return 1;
        }
        for (const MacosDownload::Release &r : list)
            std::fprintf(stdout, "%-10s  %-20s %-8s %-9s %5.1f GB  %s\n",
                         qUtf8Printable(r.product), qUtf8Printable(r.name), qUtf8Printable(r.version),
                         qUtf8Printable(r.build), r.size / 1e9, qUtf8Printable(r.date));
        return 0;
    }
    // Scans this machine, then downloads and assembles an OpenCore EFI for it.
    // Runs without a window, so agents and scripts can drive it.
    if (argc > 1 && std::strcmp(argv[1], "--build-efi") == 0) {
        QCoreApplication app(argc, argv);
        if (argc < 3) {
            std::fputs("gcp-usb-tools: --build-efi needs a destination folder\n", stderr);
            return 2;
        }
        const QVariantMap db = HackMatch::database();
        const QVariantMap report = HackMatch::evaluate(HwScan::scan(), db);
        if (report.value("verdict").toString() == "unsupported") {
            std::fputs("gcp-usb-tools: this computer can't run macOS as it is\n", stderr);
            return 1;
        }
        std::atomic_bool cancelled{false};
        const EfiBuild::Outcome out = EfiBuild::build(
            report, db, app.arguments().at(2),
            [](const QString &stage, int percent, const QString &detail) {
                std::fprintf(stderr, "[%3d%%] %s %s\n", percent, qUtf8Printable(stage), qUtf8Printable(detail));
            },
            cancelled);
        if (!out.ok) {
            std::fprintf(stderr, "gcp-usb-tools: %s\n", qUtf8Printable(out.error));
            return 1;
        }
        std::fprintf(stdout, "EFI written to %s (OpenCore %s)\n",
                     qUtf8Printable(out.efiPath), qUtf8Printable(out.ocVersion));
        if (!out.manual.isEmpty())
            std::fprintf(stdout, "Add by hand: %s\n", qUtf8Printable(out.manual.join(", ")));
        for (const QString &note : out.notes)
            std::fprintf(stdout, "Note: %s\n", qUtf8Printable(note));
        return 0;
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("gcp-usb-tools");
    app.setApplicationVersion("1.3.2");
    app.setOrganizationName("Gestão Cultural Pro");

    // Matches the window to gcp-usb-tools.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon.
    app.setDesktopFileName("gcp-usb-tools");
    app.setWindowIcon(QIcon::fromTheme("gcp-usb-tools", QIcon(":/gcp-usb-tools.svg")));

    QQuickStyle::setStyle("Material");

    // The in-app language choice lives in the app's own state, so it never
    // changes the system language; "" there follows the system.
    const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME",
                                  QDir::homePath() + "/.local/state");
    Translator translator({}, ":/i18n", stateHome + "/gcp-usb-tools/language");
    app.installTranslator(&translator);

    Theme theme;
    PortalFilePicker picker;
    Backend backend(&picker);
    EfiManager efi(&picker);
    Updater updater(app.applicationVersion());
    AiAssistant ai;
    QObject::connect(&backend, &Backend::efiMounted, &efi, [&efi](const QString &mountpoint) { efi.open(mountpoint); });
    // Quick actions from the file manager's right-click menu name what to do
    // with the file: gcp-usb-tools --mount image.iso.
    QString action;
    for (const QString &argument : app.arguments().mid(1)) {
        if (argument.startsWith("--"))
            action = argument.mid(2);
        else if (QFileInfo(argument).isFile())
            backend.setImagePath(QFileInfo(argument).absoluteFilePath());
    }

    HardwareReport hardware(&picker);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("hardwareReport", &hardware);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    // Texts built in C++ are worded again in the new language.
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::stateChanged);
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
    if (!backend.image().isEmpty()) {
        QObject *window = engine.rootObjects().first();
        if (action == "mount" || action == "extract")
            window->setProperty("page", 6);
        if (action == "mount")
            backend.mountImage();
        else if (action == "extract")
            backend.chooseExtractTarget();
        else if (action == "hash")
            backend.computeHash();
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        // So a screenshot can show an enabled primary button, the harness may
        // reveal the internal disks (never the live app's default).
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_INTERNAL"))
            backend.setShowInternal(true);
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCAN"))
            backend.scanHardware();
        if (const QString locked = qEnvironmentVariable("OMARCHY_LOOK_PASSWORD"); !locked.isEmpty())
            backend.setPasswordFile(locked);
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_MACOS"))
            backend.injectSampleMacos();
        if (const QString version = qEnvironmentVariable("OMARCHY_LOOK_UPDATE"); !version.isEmpty())
            updater.injectAvailable(version);
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    // On a normal launch, quietly ask GitHub whether a newer version exists;
    // the window only speaks up if there is one. Skipped under the look harness.
    if (qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT").isEmpty())
        QTimer::singleShot(2500, &updater, &Updater::checkOnStartup);

    return app.exec();
}
