#include <algorithm>
#include <QProcessEnvironment>
#include "backend.h"

#include "efibuild.h"
#include "macosdownload.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>

#include <unistd.h>

#include "devices.h"
#include "imageinfo.h"
#include "opencore.h"
#include "osdetect.h"
#include "imagetools.h"
#include "passwordtools.h"

Backend::Backend(FilePicker *picker, bool live, QObject *parent)
    : QObject(parent), m_picker(picker), m_live(live) {
    m_launcher = {"pkexec", QCoreApplication::applicationFilePath()};
    // What most people want from a Windows stick, as Rufus offers it.
    m_windowsOptions = {{"bypass", true}, {"online", true}, {"privacy", true}, {"regional", true},
                        {"bitlocker", false}, {"user", ""}, {"apps", QStringList()}};
    if (m_picker) {
        connect(m_picker, &FilePicker::picked, this, &Backend::picked);
        connect(m_picker, &FilePicker::failed, this, &Backend::notice);
    }
    // Drives come and go as udev adds and removes their links; a burst of
    // changes (a stick with four partitions) is read once, half a second on.
    m_refreshSoon.setSingleShot(true);
    m_refreshSoon.setInterval(500);
    connect(&m_refreshSoon, &QTimer::timeout, this, &Backend::refreshDrives);
    if (m_live) {
        refreshMountedImages();
        for (const char *dir : {"/dev/disk/by-id", "/dev/disk/by-path", "/dev"})
            if (QFileInfo(dir).isDir())
                m_watcher.addPath(dir);
        connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_refreshSoon.start(); });
        refreshDrives();
    }
}

void Backend::refreshDrives() {
    // A Backend made for tests keeps the machine it was given.
    if (!m_live)
        return;
    auto *lsblk = new QProcess(this);
    connect(lsblk, &QProcess::finished, this, [this, lsblk] {
        applyLsblk(lsblk->readAllStandardOutput());
        lsblk->deleteLater();
    });
    lsblk->start("lsblk", {"-J", "-b", "-o", Devices::lsblkColumns()});
}

void Backend::applyLsblk(const QByteArray &json) {
    m_allDrives = Devices::parse(json);
    reselect();
}

void Backend::reselect() {
    emit drivesChanged();
    // Keep the same drive selected if it's still there, else the first one.
    const QVariantList shown = drives();
    int index = -1;
    for (int i = 0; i < shown.size(); ++i)
        if (shown[i].toMap().value("path").toString() == m_drivePath)
            index = i;
    if (index < 0 && !shown.isEmpty())
        index = 0;
    m_driveIndex = index;
    m_drivePath = index >= 0 ? shown[index].toMap().value("path").toString() : QString();
    emit driveChanged();
}

QVariantList Backend::drives() const {
    QVariantList shown;
    for (const QVariant &value : m_allDrives) {
        const QVariantMap drive = value.toMap();
        if (drive.value("system").toBool())
            continue;
        if (!m_showInternal && !drive.value("removable").toBool())
            continue;
        shown << drive;
    }
    return shown;
}

QVariantList Backend::efiPartitions() const { return Devices::efiPartitions(m_allDrives); }

void Backend::setShowInternal(bool show) {
    if (show == m_showInternal)
        return;
    m_showInternal = show;
    reselect();
}

void Backend::setDriveIndex(int index) {
    const QVariantList shown = drives();
    if (index < 0 || index >= shown.size() || index == m_driveIndex)
        return;
    m_driveIndex = index;
    m_drivePath = shown[index].toMap().value("path").toString();
    emit driveChanged();
}

QVariantMap Backend::drive() const {
    const QVariantList shown = drives();
    return m_driveIndex >= 0 && m_driveIndex < shown.size() ? shown[m_driveIndex].toMap() : QVariantMap();
}

void Backend::setWindowsMode(bool on) {
    if (on == m_windowsMode)
        return;
    m_windowsMode = on;
    emit imageChanged();
}

QVariantList Backend::localInstallers(const QString &family) const {
    return ImageInfo::localInstallers(family, QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
}

void Backend::selectInstaller(const QString &family, const QString &path) {
    if (busy() || (family != "Windows" && family != "Linux"))
        return;
    if (path.isEmpty()) {
        m_image.clear();
        m_hash.clear();
        m_windowsMode = false;
        emit hashChanged();
        emit imageChanged();
        return;
    }
    setImagePath(path);
}

void Backend::setImagePath(const QString &path) {
    m_image = ImageInfo::inspect(path);
    m_image.insert(OsDetect::fromNames(m_image.value("volumeLabel").toString(), m_image.value("name").toString()));
    m_windowsMode = m_image.value("windows").toBool() || m_image.value("os").toString() == "windows";
    m_hash.clear();
    emit imageChanged();
    emit hashChanged();
    // The names say most of it; the files inside an ISO settle the rest
    // (the family when the name is plain, the architecture from its EFI loader).
    if (m_lister)
        m_lister->kill();
    if (m_image.value("kind").toString() != "iso")
        return;
    auto *lister = new QProcess(this);
    m_lister = lister;
    connect(lister, &QProcess::finished, this, [this, lister, path] {
        lister->deleteLater();
        if (m_image.value("path").toString() != path)
            return;
        const QStringList entries = QString::fromUtf8(lister->readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        m_image = OsDetect::refine(m_image, entries.mid(0, 20000));
        if (!m_windowsMode && m_image.value("os").toString() == "windows" && !m_image.value("hybrid").toBool())
            m_windowsMode = true;
        emit imageChanged();
    });
    lister->start("bsdtar", {"-tf", path});
}

void Backend::setWindowsOptions(const QVariantMap &options) {
    if (options == m_windowsOptions)
        return;
    m_windowsOptions = options;
    emit windowsOptionsChanged();
}

QVariantList Backend::wingetCatalog() {
    // Common free apps, by their winget ids, in the order shown.
    static const char *apps[][2] = {
        {"Google.Chrome", "Google Chrome"}, {"Mozilla.Firefox", "Firefox"}, {"Brave.Brave", "Brave"},
        {"7zip.7zip", "7-Zip"}, {"VideoLAN.VLC", "VLC"}, {"TheDocumentFoundation.LibreOffice", "LibreOffice"},
        {"Adobe.Acrobat.Reader.64-bit", "Adobe Acrobat Reader"}, {"Notepad++.Notepad++", "Notepad++"},
        {"9NKSQGP7F2NH", "WhatsApp"}, {"Telegram.TelegramDesktop", "Telegram"}, {"Discord.Discord", "Discord"},
        {"Zoom.Zoom", "Zoom"}, {"Spotify.Spotify", "Spotify"}, {"Valve.Steam", "Steam"},
        {"OBSProject.OBSStudio", "OBS Studio"}, {"GIMP.GIMP", "GIMP"}, {"Inkscape.Inkscape", "Inkscape"},
        {"Microsoft.VisualStudioCode", "Visual Studio Code"}, {"Git.Git", "Git"}, {"Python.Python.3.13", "Python 3"},
        {"AnyDeskSoftwareGmbH.AnyDesk", "AnyDesk"}, {"Google.Drive", "Google Drive"}, {"Dropbox.Dropbox", "Dropbox"},
        {"qBittorrent.qBittorrent", "qBittorrent"}, {"Microsoft.PowerToys", "PowerToys"},
    };
    QVariantList list;
    for (const auto &app : apps)
        list << QVariantMap{{"id", app[0]}, {"name", app[1]}};
    return list;
}

void Backend::setMacFolder(const QString &purpose, const QString &path) {
    if (purpose == "macEfi") {
        // Accept the EFI folder, the partition that holds it, or OC/.
        QString efi = QDir::cleanPath(path);
        if (QFile::exists(efi + "/EFI/OC/config.plist"))
            efi += "/EFI";
        else if (QFileInfo(efi).fileName() == "OC")
            efi = QFileInfo(efi).path();
        m_macEfi = efi;
    } else if (purpose == "macRecovery") {
        QString recovery = QDir::cleanPath(path);
        if (QFile::exists(recovery + "/com.apple.recovery.boot/BaseSystem.dmg"))
            recovery += "/com.apple.recovery.boot";
        m_macRecovery = recovery;
    } else if (purpose == "macOffline") {
        m_macOffline = QDir::cleanPath(path);
    }
    emit macChanged();
}

void Backend::chooseImage() {
    if (!m_picker)
        return;
    FilePicker::Request request;
    request.purpose = "image";
    request.title = tr("Choose a disk image");
    request.filterName = tr("Disk images");
    request.patterns = {"*.iso", "*.img", "*.raw", "*.bin", "*.dd", "*.xz", "*.gz", "*.zst", "*.bz2", "*.dmg", "*.ISO", "*.IMG"};
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    m_picker->pick(request);
}

void Backend::chooseFolder(const QString &purpose) {
    if (!m_picker)
        return;
    FilePicker::Request request;
    request.purpose = purpose;
    request.directory = true;
    if (purpose == "macEfi")
        request.title = tr("Choose the EFI folder");
    else if (purpose == "macRecovery")
        request.title = tr("Choose the folder with BaseSystem.dmg");
    else
        request.title = tr("Choose the folder with the full installer");
    request.startFolder = QDir::homePath();
    m_picker->pick(request);
}

void Backend::chooseBackupTarget() {
    if (!m_picker || drive().isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "backup";
    request.title = tr("Save the drive as an image");
    request.save = true;
    request.filterName = tr("Disk images");
    request.patterns = {"*.img"};
    request.suggestedName = QStringLiteral("%1-%2.img")
                                .arg(drive().value("model").toString().simplified().replace(' ', '-'),
                                     QDate::currentDate().toString("yyyy-MM-dd"));
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void Backend::picked(const QString &purpose, const QUrl &url) {
    const QString path = url.toLocalFile();
    if (path.isEmpty())
        return;
    if (purpose == "image")
        setImagePath(path);
    else if (purpose == "backup")
        runHelper("backup", {"--device", drive().value("path").toString(), "--output", path, "--owner", owner()});
    else if (purpose.startsWith("mac"))
        setMacFolder(purpose, path);
    else if (purpose == "extract")
        extractTo(path);
    else if (purpose == "recover")
        runHelper("recover", {"--device", drive().value("path").toString(), "--output", path, "--owner", owner()});
    else if (purpose == "password")
        setPasswordFile(path);
    else if (purpose == "efibuild")
        buildEfi(path);
    else if (purpose == "unlock")
        unlockFile(path);
    else if (purpose == "macdownload")
        downloadMacos(m_pendingMacProduct, path);
}

void Backend::listMacos() {
    if (m_macosListing)
        return;
    m_macosListing = true;
    emit macosReleasesChanged();
    auto *thread = QThread::create([this, locker = std::make_shared<QEventLoopLocker>()] {
        static std::atomic_bool never{false};
        const QList<MacosDownload::Release> list = MacosDownload::catalog(never);
        QMetaObject::invokeMethod(this, [this, list] {
            m_macosCache = list;
            m_macosReleases.clear();
            for (const MacosDownload::Release &r : list)
                m_macosReleases << QVariantMap{{"product", r.product}, {"name", r.name},
                                               {"version", r.version}, {"build", r.build},
                                               {"size", r.size}, {"sizeText", formatSize(r.size)},
                                               {"date", r.date}};
            m_macosListing = false;
            emit macosReleasesChanged();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Backend::chooseMacosTarget(const QString &product) {
    if (!m_picker || busy())
        return;
    m_pendingMacProduct = product;
    FilePicker::Request request;
    request.purpose = "macdownload";
    request.directory = true;
    request.title = tr("Choose where to save the macOS installer");
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    m_picker->pick(request);
}

void Backend::downloadMacos(const QString &product, const QString &dir) {
    MacosDownload::Release release;
    for (const MacosDownload::Release &r : m_macosCache)
        if (r.product == product)
            release = r;
    if (release.url.isEmpty() || busy())
        return;
    auto result = std::make_shared<MacosDownload::Outcome>();
    runLocal("macdownload", "macdownload",
             [release, dir, result](const std::atomic_bool &cancelled, auto progress) -> QString {
                 *result = MacosDownload::download(release, dir, cancelled, progress);
                 if (!result->ok)
                     return result->error.isEmpty() ? QStringLiteral("cancelled") : result->error;
                 return {};
             },
             [this, result] {
                 if (result->ok) {
                     m_detail = tr("The macOS installer was saved.");
                     openFolder(QFileInfo(result->path).absolutePath());
                 }
             });
}

void Backend::injectSampleMacos() {
    m_macosReleases = {
        QVariantMap{{"product","142-74223"},{"name","macOS Tahoe"},{"version","26.7.4"},{"build","25G429"},{"size",qint64(18400000000LL)},{"sizeText",formatSize(18400000000LL)},{"date","2026-12-14"}},
        QVariantMap{{"product","142-73801"},{"name","macOS Sequoia"},{"version","15.8.4"},{"build","24H326"},{"size",qint64(15700000000LL)},{"sizeText",formatSize(15700000000LL)},{"date","2026-12-14"}},
        QVariantMap{{"product","140-88558"},{"name","macOS Sonoma"},{"version","14.8.9"},{"build","23J631"},{"size",qint64(13700000000LL)},{"sizeText",formatSize(13700000000LL)},{"date","2026-08-24"}},
        QVariantMap{{"product","093-22004"},{"name","macOS Ventura"},{"version","13.7.8"},{"build","22H730"},{"size",qint64(12200000000LL)},{"sizeText",formatSize(12200000000LL)},{"date","2025-08-27"}}};
    emit macosReleasesChanged();
}

void Backend::chooseEfiTarget() {
    if (!m_picker || m_hackReport.isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "efibuild";
    request.directory = true;
    request.title = tr("Choose where to put the EFI folder");
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void Backend::buildEfi(const QString &dir) {
    if (busy() || m_hackReport.isEmpty()
        || m_hackReport.value("verdict").toString() == "unsupported")
        return;
    m_efiResult.clear();
    emit efiResultChanged();
    const QVariantMap report = m_hackReport;
    const QVariantMap db = HackMatch::database();
    auto result = std::make_shared<EfiBuild::Outcome>();
    runLocal("efibuild", "efibuild",
             [this, report, db, dir, result](const std::atomic_bool &cancelled, auto progress) -> QString {
                 *result = EfiBuild::build(report, db, dir,
                     [this, &progress](const QString &stage, int percent, const QString &detail) {
                         progress(percent, 100);
                         // Show the human step text while it runs.
                         QMetaObject::invokeMethod(this, [this, stage, detail] {
                             m_detail = detail.isEmpty() ? stage : stage + " " + detail;
                             emit stateChanged();
                         }, Qt::QueuedConnection);
                     }, cancelled);
                 if (!result->ok)
                     return result->error.isEmpty() ? QStringLiteral("cancelled") : result->error;
                 return {};
             },
             [this, result] {
                 if (!result->ok)
                     return;
                 m_efiResult = QVariantMap{{"efiPath", result->efiPath}, {"ocVersion", result->ocVersion},
                                           {"manual", result->manual}, {"notes", result->notes}};
                 emit efiResultChanged();
             });
}

void Backend::computeHash() {
    const QString path = m_image.value("path").toString();
    if (path.isEmpty() || m_hashing)
        return;
    m_hashing = true;
    m_hash.clear();
    emit hashChanged();
    // Hashing gigabytes takes a while: on its own thread, and the app keeps
    // running until it's done even if the window closes.
    auto *thread = QThread::create([this, path, locker = std::make_shared<QEventLoopLocker>()] {
        QFile file(path);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        const QString result = file.open(QIODevice::ReadOnly) && hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString();
        QMetaObject::invokeMethod(this, [this, result, path] {
            if (path != m_image.value("path").toString())
                return;
            m_hash = result.isEmpty() ? tr("Could not read the image") : result;
            m_hashing = false;
            emit hashChanged();
        });
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

QString Backend::owner() const { return QStringLiteral("%1:%2").arg(getuid()).arg(getgid()); }

void Backend::writeImage(bool verify) {
    const QString path = m_image.value("path").toString();
    if (path.isEmpty() || drive().isEmpty())
        return;
    QStringList args{"--image", path, "--device", drive().value("path").toString()};
    if (m_showInternal)
        args << "--allow-internal";
    if (m_windowsMode) {
        args << "--table" << "gpt" << "--label" << m_image.value("volumeLabel").toString().left(11);
        const QVariantMap &o = m_windowsOptions;
        if (o.value("bypass").toBool())
            args << "--win-bypass";
        if (o.value("online").toBool())
            args << "--win-online";
        if (o.value("privacy").toBool())
            args << "--win-privacy";
        if (o.value("bitlocker").toBool())
            args << "--win-bitlocker";
        static const QRegularExpression userName("^[A-Za-z0-9._ -]{1,20}$");
        const QString user = o.value("user").toString().trimmed();
        if (userName.match(user).hasMatch())
            args << "--win-user" << user;
        if (o.value("regional").toBool())
            args << "--win-locale" << QLocale().name().replace('_', '-');
        const QStringList apps = o.value("apps").toStringList();
        if (!apps.isEmpty())
            args << "--win-apps" << apps.join(',');
        runHelper("windows", args);
        return;
    }
    if (verify)
        args << "--verify";
    runHelper("write", args);
}

void Backend::formatDrive(const QString &table, const QString &fs, const QString &label) {
    if (drive().isEmpty())
        return;
    QStringList args{"--device", drive().value("path").toString(), "--table", table, "--fs", fs,
                     "--label", label.isEmpty() ? QStringLiteral("USB") : label, "--owner", owner()};
    if (m_showInternal)
        args << "--allow-internal";
    runHelper("format", args);
}

void Backend::repairDrive() {
    if (drive().isEmpty())
        return;
    QStringList args{"--device", drive().value("path").toString()};
    if (m_showInternal)
        args << "--allow-internal";
    runHelper("repair", args);
}

void Backend::surfaceScan() {
    if (drive().isEmpty())
        return;
    runHelper("scan", {"--device", drive().value("path").toString()});
}

void Backend::chooseRecoverTarget() {
    if (!m_picker || drive().isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "recover";
    request.directory = true;
    request.title = tr("Choose a folder on ANOTHER disk for the recovered files");
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void Backend::installTools() {
    runHelper("install-tools", {});
}

void Backend::scanHardware() {
    if (m_scanning)
        return;
    m_scanning = true;
    emit hackReportChanged();
    auto *thread = QThread::create([this, locker = std::make_shared<QEventLoopLocker>()] {
        const QVariantMap report = HackMatch::evaluate(HwScan::scan(), HackMatch::database());
        QMetaObject::invokeMethod(this, [this, report] {
            m_hackReport = report;
            m_scanning = false;
            emit hackReportChanged();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Backend::choosePasswordFile() {
    if (!m_picker)
        return;
    FilePicker::Request request;
    request.purpose = "password";
    request.title = tr("Choose your locked file");
    request.filterName = tr("Protected files");
    request.patterns = {"*.pdf", "*.doc", "*.docx", "*.xls", "*.xlsx", "*.ppt", "*.pptx",
                        "*.odt", "*.ods", "*.odp", "*.zip", "*.rar", "*.7z"};
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void Backend::recoverPassword(const QString &hintWords) {
    const QString file = m_passwordFile.value("path").toString();
    if (file.isEmpty() || busy())
        return;
    m_recoveredPassword.clear();
    emit passwordChanged();
    const QStringList hints = hintWords.split(QRegularExpression("[\\s,;\\n]+"), Qt::SkipEmptyParts);
    const QString workDir = QDir::tempPath() + "/gcp-usb-tools-pw-" + QString::number(QCoreApplication::applicationPid());
    auto result = std::make_shared<PasswordTools::Outcome>();
    runLocal("password", "password", [file, hints, workDir, result](const std::atomic_bool &cancelled, auto progress) -> QString {
        *result = PasswordTools::recover(file, hints, workDir, cancelled, progress);
        if (!result->ok && !result->error.isEmpty())
            return result->error;
        return {};
    }, [this, result] {
        if (result->found) {
            m_recoveredPassword = result->password;
            m_detail = tr("Password found.");
        } else if (m_outcome == Succeeded) {
            // It ran to the end without a match: not a failure, just no luck.
            m_outcome = Failed;
            m_detail = tr("No password from the dictionary opened the file. Try adding more hint words you might have used.");
        }
        emit passwordChanged();
        emit stateChanged();
    });
}

void Backend::cloneDrive(const QString &sourcePath, const QString &targetPath, bool verify) {
    if (sourcePath.isEmpty() || targetPath.isEmpty() || sourcePath == targetPath)
        return;
    QVariantMap target;
    for (const QVariant &drive : m_allDrives)
        if (drive.toMap().value("path").toString() == targetPath)
            target = drive.toMap();
    if (target.isEmpty() || target.value("system").toBool())
        return;
    QStringList args{"--source", sourcePath, "--device", targetPath};
    // The page lists internal disks as destinations on purpose.
    if (!target.value("removable").toBool())
        args << "--allow-internal";
    if (verify)
        args << "--verify";
    runHelper("clone", args);
}

void Backend::createMacUsb() {
    if (drive().isEmpty() || m_macEfi.isEmpty())
        return;
    QStringList args{"--device", drive().value("path").toString(), "--efi", m_macEfi};
    if (!m_macRecovery.isEmpty())
        args << "--recovery" << m_macRecovery;
    if (!m_macOffline.isEmpty())
        args << "--offline" << m_macOffline;
    if (m_showInternal)
        args << "--allow-internal";
    runHelper("opencore", args);
}

void Backend::runHelper(const QString &operation, const QStringList &arguments) {
    if (m_process)
        return;
    m_operation = operation;
    m_stage = "auth";
    m_progress = -1;
    m_bytes = 0;
    m_speed = 0;
    m_remaining = -1;
    m_outcome = None;
    m_detail.clear();
    m_error.clear();
    m_done = false;
    m_buffer.clear();
    if (!m_reports.isEmpty()) {
        m_reports.clear();
        emit reportsChanged();
    }
    m_process = new QProcess(this);
    // The work outlives the window: closing it mid-write must not cut it off.
    auto locker = std::make_shared<QEventLoopLocker>();
    connect(m_process, &QProcess::readyReadStandardOutput, this, &Backend::readHelper);
    connect(m_process, &QProcess::finished, this, [this, locker](int exitCode) { helperFinished(exitCode); });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_error = tr("pkexec could not be started; is polkit installed?");
            helperFinished(1);
        }
    });
    m_clock.start();
    QStringList command = m_launcher;
    const QString program = command.takeFirst();
    m_process->start(program, command + QStringList{"--helper", operation} + arguments);
    emit stateChanged();
}

void Backend::readHelper() {
    if (!m_process)
        return;
    m_buffer += m_process->readAllStandardOutput();
    qsizetype newline;
    bool changed = false;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_buffer.left(newline)).trimmed();
        m_buffer.remove(0, newline + 1);
        const QString word = line.section(' ', 0, 0), rest = line.section(' ', 1);
        if (word == "STAGE") {
            m_stage = rest;
            m_progress = -1;
            m_remaining = -1;
            m_clock.restart();
            m_bytes = 0;
        } else if (word == "PROGRESS") {
            const qint64 done = rest.section(' ', 0, 0).toLongLong(), total = rest.section(' ', 1, 1).toLongLong();
            const double seconds = m_clock.elapsed() / 1000.0;
            m_speed = seconds > 0.5 ? done / seconds : 0;
            m_bytes = done;
            m_progress = total > 0 ? qBound(0.0, double(done) / double(total), 1.0) : -1;
            // Wait a few seconds for the speed to settle, then smooth it so
            // the estimate doesn't jump with every flush to the drive.
            if (total > 0 && m_speed > 0 && seconds >= 3) {
                const int estimate = int((total - done) / m_speed);
                m_remaining = m_remaining < 0 ? estimate : int(0.8 * m_remaining + 0.2 * estimate);
            }
        } else if (word == "STEP") {
            const int done = rest.section(' ', 0, 0).toInt(), total = rest.section(' ', 1, 1).toInt();
            m_progress = total > 0 ? qBound(0.0, double(done) / total, 1.0) : -1;
        } else if (word == "ERROR") {
            m_error = rest;
        } else if (word == "SHA256") {
            m_detail = "SHA-256: " + rest;
        } else if (word == "DONE") {
            m_done = true;
        } else if (word == "CANCELLED") {
            m_outcome = Cancelled;
        } else if (word == "REPORT") {
            m_reports << QVariantMap{{"kind", rest.section(' ', 0, 0) == "surface" ? "surface" : "partition"},
                                     {"path", rest.section(' ', 0, 0)}, {"result", rest.section(' ', 1, 1)},
                                     {"detail", rest.section(' ', 2)}};
            emit reportsChanged();
        } else if (word == "FOUND") {
            m_detail = tr("%n file(s) found so far…", "", rest.toInt());
        }
        changed = true;
    }
    if (changed)
        emit stateChanged();
}

void Backend::helperFinished(int exitCode) {
    if (!m_process)
        return;
    readHelper();
    m_process->deleteLater();
    m_process = nullptr;
    if (m_outcome == Cancelled) {
        m_detail.clear();
    } else if (m_done && exitCode == 0) {
        m_outcome = Succeeded;
        m_progress = 1;
        m_remaining = 0;
    } else {
        m_outcome = Failed;
        // pkexec exits 126 when the password dialog was dismissed, 127 when
        // the user may not authenticate at all.
        if (m_error.isEmpty() && (exitCode == 126 || exitCode == 127))
            m_error = tr("Authorization was cancelled or refused");
        m_detail = m_error.isEmpty() ? tr("The helper stopped unexpectedly (exit code %1)").arg(exitCode) : m_error;
    }
    m_stage.clear();
    emit stateChanged();
    refreshDrives();
}

QString Backend::status() const {
    if (m_stage == "auth")
        return tr("Waiting for authorization…");
    if (m_stage == "unmount")
        return tr("Unmounting the drive…");
    if (m_stage == "partition")
        return tr("Creating the partition table…");
    if (m_stage == "filesystem")
        return tr("Creating the file system…");
    if (m_stage == "write")
        return tr("Writing the image…");
    if (m_stage == "sync")
        return tr("Flushing the last data to the drive…");
    if (m_stage == "verify")
        return tr("Verifying what was written…");
    if (m_stage == "inspect")
        return tr("Reading the ISO…");
    if (m_stage == "copy")
        return tr("Copying files…");
    if (m_stage == "split")
        return tr("Splitting the Windows install image…");
    if (m_stage == "read")
        return tr("Reading the drive…");
    if (m_stage == "mount")
        return tr("Mounting the image…");
    if (m_stage == "extract")
        return tr("Extracting the image…");
    if (m_stage == "decompress")
        return tr("Decompressing the image…");
    if (m_stage == "clone")
        return tr("Cloning the disk…");
    if (m_stage == "repair")
        return tr("Checking and repairing the drive…");
    if (m_stage == "scan")
        return tr("Reading every sector…");
    if (m_stage == "recover")
        return tr("Searching for recoverable files…");
    if (m_stage == "password")
        return tr("Trying the dictionary…");
    if (m_stage == "unlock-file")
        return tr("Removing the protection…");
    if (m_stage == "macdownload")
        return tr("Downloading macOS from Apple…");
    if (m_stage == "install")
        return tr("Installing the tools…");
    if (m_stage == "answers")
        return tr("Adding the Windows Setup options…");
    if (m_stage == "efibuild")
        return m_detail.isEmpty() ? tr("Building the EFI folder…") : m_detail;
    if (m_outcome == Succeeded)
        return tr("Done. The drive is ready.");
    if (m_outcome == Failed)
        return tr("The operation failed.");
    if (m_outcome == Cancelled)
        return tr("Cancelled. The drive may be incomplete: format it before use.");
    return tr("Ready");
}

void Backend::cancel() {
    if (m_process)
        m_process->write("cancel\n");
    if (m_cancelLocal)
        *m_cancelLocal = true;
}

// Work done as the user, without the helper: on a worker thread, reporting
// through the same status bar.
void Backend::runLocal(const QString &operation, const QString &stage,
                       std::function<QString(const std::atomic_bool &, std::function<void(qint64, qint64)>)> work,
                       std::function<void()> after) {
    if (busy())
        return;
    m_localJob = true;
    m_operation = operation;
    m_stage = stage;
    m_progress = -1;
    m_bytes = 0;
    m_speed = 0;
    m_remaining = -1;
    m_outcome = None;
    m_detail.clear();
    m_cancelLocal = std::make_shared<std::atomic_bool>(false);
    m_clock.start();
    emit stateChanged();
    auto cancelled = m_cancelLocal;
    auto *thread = QThread::create([this, work, after, cancelled, locker = std::make_shared<QEventLoopLocker>()] {
        const QString error = work(*cancelled, [this](qint64 done, qint64 total) {
            QMetaObject::invokeMethod(this, [this, done, total] { localProgress(done, total); }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(this, [this, error, after] {
            m_localJob = false;
            m_cancelLocal.reset();
            m_stage.clear();
            if (error == "cancelled") {
                m_outcome = Cancelled;
            } else if (error.isEmpty()) {
                m_outcome = Succeeded;
                m_progress = 1;
                m_remaining = 0;
            } else {
                m_outcome = Failed;
                m_detail = error;
            }
            emit stateChanged();
            if (after)
                after();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Backend::localProgress(qint64 done, qint64 total) {
    const double seconds = m_clock.elapsed() / 1000.0;
    m_bytes = done;
    m_speed = seconds > 0.5 ? done / seconds : 0;
    m_progress = total > 0 ? qBound(0.0, double(done) / double(total), 1.0) : -1;
    if (total > 0 && m_speed > 0 && seconds >= 3) {
        const int estimate = int((total - done) / m_speed);
        m_remaining = m_remaining < 0 ? estimate : int(0.8 * m_remaining + 0.2 * estimate);
    }
    emit stateChanged();
}

void Backend::mountImage() {
    const QString path = m_image.value("path").toString();
    if (path.isEmpty())
        return;
    auto mounts = std::make_shared<QStringList>();
    runLocal("mount", "mount", [path, mounts](const std::atomic_bool &, auto) {
        QString error;
        ImageTools::mount(path, mounts.get(), &error);
        return error;
    }, [this, mounts] {
        refreshMountedImages();
        if (!mounts->isEmpty())
            openFolder(mounts->first());
    });
}

void Backend::unmountImage(const QString &loop) {
    runLocal("unmount", "unmount", [loop](const std::atomic_bool &, auto) { return ImageTools::unmount(loop); },
             [this] { refreshMountedImages(); });
}

void Backend::refreshMountedImages() {
    auto *thread = QThread::create([this] {
        const QVariantList images = ImageTools::attached();
        QMetaObject::invokeMethod(this, [this, images] {
            if (images == m_mountedImages)
                return;
            m_mountedImages = images;
            emit mountedImagesChanged();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Backend::setPasswordFile(const QString &path) {
    const PasswordTools::Kind kind = PasswordTools::identify(path);
    // Editing protection (sheet/workbook/document/VBA) is a separate thing
    // from an open password: it is removed outright, no cracking needed.
    const PasswordTools::Protection lock = PasswordTools::detectProtection(path);
    m_passwordFile = {{"path", path}, {"name", QFileInfo(path).fileName()},
                      {"type", kind.name}, {"supported", kind.supported},
                      {"locks", lock.what}, {"removable", lock.removable}, {"lockNote", lock.note}};
    m_recoveredPassword.clear();
    emit passwordChanged();
}

void Backend::chooseUnlockTarget() {
    if (!m_picker || m_passwordFile.value("path").toString().isEmpty())
        return;
    const QString source = m_passwordFile.value("path").toString();
    FilePicker::Request request;
    request.purpose = "unlock";
    request.save = true;
    request.title = tr("Save the unlocked copy");
    request.suggestedName = tr("%1 (unlocked).%2").arg(QFileInfo(source).completeBaseName(),
                                                       QFileInfo(source).suffix());
    request.startFolder = QFileInfo(source).absolutePath();
    m_picker->pick(request);
}

void Backend::unlockFile(const QString &outPath) {
    const QString file = m_passwordFile.value("path").toString();
    if (file.isEmpty() || busy())
        return;
    auto result = std::make_shared<PasswordTools::Outcome>();
    runLocal("unlock", "unlock-file",
             [file, outPath, result](const std::atomic_bool &cancelled, auto progress) -> QString {
                 *result = PasswordTools::unlock(file, outPath, cancelled, progress);
                 return result->ok ? QString() : result->error;
             },
             [this, result, outPath] {
                 if (result->ok) {
                     m_detail = tr("Saved the unlocked copy.");
                     openFolder(QFileInfo(outPath).absolutePath());
                 }
             });
}

void Backend::extractTo(const QString &folder) {
    const QString image = m_image.value("path").toString();
    const QString compression = m_image.value("compression").toString();
    // name.img.xz → name.img; name.iso → a folder called name.
    QString base = QFileInfo(image).fileName();
    if (!compression.isEmpty())
        base = base.section('.', 0, -2);
    if (!compression.isEmpty()) {
        const QStringList command = ImageInfo::decompressor(compression, image);
        QString target = folder + "/" + base;
        if (!target.contains(QRegularExpression("\\.(img|iso|raw|bin)$", QRegularExpression::CaseInsensitiveOption)))
            target += ".img";
        runLocal("extract", "decompress", [command, target](const std::atomic_bool &cancelled, auto progress) {
            return ImageTools::decompress(command, target, cancelled, progress);
        }, [this, folder] { openFolder(folder); });
        return;
    }
    QString target = folder + "/" + QFileInfo(base).completeBaseName();
    for (int n = 2; QFileInfo::exists(target); ++n)
        target = folder + "/" + QFileInfo(base).completeBaseName() + "-" + QString::number(n);
    runLocal("extract", "extract", [image, target](const std::atomic_bool &cancelled, auto progress) {
        return ImageTools::extract(image, target, cancelled, progress);
    }, [this, target] { openFolder(target); });
}

void Backend::chooseExtractTarget() {
    if (!m_picker || m_image.value("path").toString().isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "extract";
    request.directory = true;
    request.title = tr("Choose where to extract the image");
    request.startFolder = QFileInfo(m_image.value("path").toString()).path();
    m_picker->pick(request);
}

void Backend::dismissOutcome() {
    m_outcome = None;
    m_detail.clear();
    m_progress = 0;
    emit stateChanged();
}

void Backend::eject() {
    const QString path = drive().value("path").toString();
    if (path.isEmpty())
        return;
    for (const QVariant &part : drive().value("partitions").toList())
        if (!part.toMap().value("mountpoint").toString().isEmpty())
            QProcess::execute("udisksctl", {"unmount", "-b", part.toMap().value("path").toString()});
    runUdisks({"power-off", "-b", path});
}

void Backend::mountPartition(const QString &path) { runUdisks({"mount", "-b", path}, path); }

void Backend::openOpenCoreEfi() {
    auto ordered = efiPartitions();
    std::stable_partition(ordered.begin(), ordered.end(), [](const QVariant &v) {
        return v.toMap().value("system").toBool();
    });

    // Anything already mounted that holds an OpenCore EFI: open it at once.
    for (const QVariant &v : ordered) {
        const QString mount = v.toMap().value("mountpoint").toString();
        if (!mount.isEmpty() && !OpenCore::resolveEfi(mount).isEmpty()) {
            emit efiMounted(mount);
            return;
        }
    }

    // Otherwise mount the unmounted candidates one by one and check each.
    QStringList toTry;
    for (const QVariant &v : ordered)
        if (v.toMap().value("mountpoint").toString().isEmpty())
            toTry << v.toMap().value("path").toString();
    if (toTry.isEmpty()) {
        emit notice(tr("No OpenCore EFI was found on the drives. Mount an EFI partition and open it from the list above."));
        return;
    }
    tryMountForOpenCore(toTry, 0);
}

// udisksctl localizes its "mounted ... at ..." response. Keep parsing
// independent of desktop language without changing the UI locale.
static QProcess *diskService(Backend *backend) {
    auto *process = new QProcess(backend);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process->setProcessEnvironment(env);
    process->setProcessChannelMode(QProcess::MergedChannels);
    QObject::connect(process, &QProcess::errorOccurred, backend, [backend, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit backend->notice("udisksctl: " + process->errorString());
            process->deleteLater();
        }
    });
    return process;
}

void Backend::tryMountForOpenCore(const QStringList &paths, int index) {
    if (index >= paths.size()) {
        emit notice(tr("No OpenCore EFI was found on the drives. Mount an EFI partition and open it from the list above."));
        return;
    }
    auto *process = diskService(this);
    connect(process, &QProcess::finished, this, [this, process, paths, index](int code) {
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        // "Mounted /dev/nvme0n1p1 at /run/..." or "... already mounted at /run/...".
        const QString mount = output.section(" at ", 1).trimmed().remove(QRegularExpression("\\.$"));
        refreshDrives();
        if (code == 0 && QDir::isAbsolutePath(mount) && !OpenCore::resolveEfi(mount).isEmpty()) {
            emit efiMounted(mount);
            return;
        }
        tryMountForOpenCore(paths, index + 1);
    });
    process->start("udisksctl", {"mount", "-b", paths.at(index)});
}

void Backend::mountAndOpen(const QString &path) {
    auto *process = diskService(this);
    connect(process, &QProcess::finished, this, [this, process](int code) {
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        const QString mountpoint = output.section(" at ", 1).trimmed().remove(QRegularExpression("\\.$"));
        if (code != 0)
            emit notice(output.isEmpty() ? tr("The disk service refused the request") : output);
        else if (!mountpoint.isEmpty())
            openFolder(mountpoint);
        refreshDrives();
    });
    process->start("udisksctl", {"mount", "-b", path});
}

void Backend::unmountPartition(const QString &path) { runUdisks({"unmount", "-b", path}); }

void Backend::runUdisks(const QStringList &arguments, const QString &efiPath) {
    auto *process = diskService(this);
    connect(process, &QProcess::finished, this, [this, process, efiPath](int code) {
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        if (code != 0) {
            emit notice(output.isEmpty() ? tr("The disk service refused the request") : output);
        } else if (!efiPath.isEmpty()) {
            // "Mounted /dev/sdb1 at /run/media/user/EFI"
            const QString mountpoint = output.section(" at ", 1).trimmed().remove(QRegularExpression("\\.$"));
            if (QDir::isAbsolutePath(mountpoint)) {
                const auto folder = QDir(mountpoint).filePath("EFI");
                openFolder(QDir(folder).exists() ? folder : mountpoint);
                if (!OpenCore::resolveEfi(mountpoint).isEmpty())
                    emit efiMounted(mountpoint);
            } else {
                emit notice(tr("The disk service refused the request"));
            }
        }
        refreshDrives();
    });
    process->start("udisksctl", arguments);
}

void Backend::copyText(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void Backend::openFolder(const QString &path) { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); }

QString Backend::formatSize(qint64 bytes) const {
    const QLocale locale;
    if (bytes >= 1000LL * 1000 * 1000)
        return tr("%1 GB").arg(locale.toString(bytes / 1e9, 'f', 1));
    if (bytes >= 1000LL * 1000)
        return tr("%1 MB").arg(locale.toString(bytes / 1e6, 'f', 0));
    return tr("%1 KB").arg(locale.toString(qMax<qint64>(1, bytes / 1000)));
}
