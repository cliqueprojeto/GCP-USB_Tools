#include "desktopbackend.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include "efibuild.h"
#include "efimanager.h"
#include "hackmatch.h"
#include "hwscan.h"
#include "imageinfo.h"
#include "imagetools.h"
#include "macosdownload.h"
#include "opencore.h"
#include "operations.h"
#include "osdetect.h"
#include "passwordtools.h"

using DesktopStorage::Disk;

// Native EFI-partition listing per external disk (for the EFI & Kexts page).
// Implemented per platform in storage_mac.cpp / storage_win.cpp.
namespace DesktopStorage {
QVariantList efiPartitionsOf(const Disk &disk);
}

DesktopBackend::DesktopBackend(FilePicker *picker, QObject *parent)
    : QObject(parent), m_picker(picker) {
    m_windowsOptions = {{"bypass", true}, {"online", true}, {"privacy", true}, {"regional", true},
                        {"bitlocker", false}, {"user", ""}, {"apps", QStringList()}};
    if (m_picker) {
        connect(m_picker, &FilePicker::picked, this, &DesktopBackend::picked);
        connect(m_picker, &FilePicker::failed, this, &DesktopBackend::notice);
    }
    refreshMountedImages();
    refreshDrives();
}

// ---- drives -------------------------------------------------------------

void DesktopBackend::refreshDrives() {
    const auto refreshId = ++m_refreshId;
    auto *thread = QThread::create([this, refreshId, locker = std::make_shared<QEventLoopLocker>()] {
        QString error;
        const QList<Disk> disks = DesktopStorage::externalDisks(error);
        // Enumerate EFI partitions here, off the GUI thread: on Windows each is a
        // cold PowerShell call, and running them on the main thread froze the
        // interface at startup (the window never became responsive to close).
        QVariantList efi;
        for (const Disk &disk : disks) {
            const QString path = DesktopStorage::nativePath(disk);
            for (const QVariant &part : DesktopStorage::efiPartitionsOf(disk)) {
                QVariantMap map = part.toMap();
                map.insert("drive", path);
                map.insert("model", disk.name.isEmpty() ? disk.id : disk.name);
                map.insert("system", false);
                efi << map;
            }
        }
        // The internal startup disk's EFI (for adding kexts to the live install).
        efi << DesktopStorage::systemEfiPartitions();
        QMetaObject::invokeMethod(this, [this, disks, efi, refreshId, error] {
            if (refreshId != m_refreshId)
                return;
            applyDisks(disks, efi);
            if (!error.isEmpty())
                emit notice(error);
            if (m_openAfterRefresh.isEmpty())
                return;
            const QString path = m_openAfterRefresh;
            m_openAfterRefresh.clear();
            for (const auto &entry : efi) {
                const auto part = entry.toMap();
                const QString mount = part.value("mountpoint").toString();
                if (part.value("path") != path || mount.isEmpty())
                    continue;
                const auto folder = QDir(mount).filePath("EFI");
                openFolder(QDir(folder).exists() ? folder : mount);
                if (!OpenCore::resolveEfi(mount).isEmpty())
                    emit efiMounted(mount);
                return;
            }
            m_outcome = Failed;
            m_detail = "Não foi possível localizar a EFI montada. Atualize a lista.";
            emit stateChanged();
        },
                                  Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void DesktopBackend::applyDisks(const QList<Disk> &disks, const QVariantList &efiPartitions) {
    m_diskList = disks;
    m_allDrives.clear();
    m_efiPartitions = efiPartitions;
    for (const Disk &disk : disks) {
        const QString path = DesktopStorage::nativePath(disk);
        QVariantList partitions;
        for (const QString &volume : disk.volumes) {
            const QString folder = QDir(volume).path();
            partitions << QVariantMap{{"path", folder}, {"name", QFileInfo(folder).fileName()},
                                      {"label", QFileInfo(folder).fileName()}, {"fstype", ""},
                                      {"size", qint64(0)}, {"mountpoint", folder}, {"efi", false}};
        }
        m_allDrives << QVariantMap{{"path", path}, {"name", disk.id}, {"model", disk.name.isEmpty() ? disk.id : disk.name},
                                   {"size", disk.size}, {"transport", "usb"}, {"removable", true},
                                   {"system", false}, {"partitions", partitions}, {"id", disk.id}, {"identity", disk.uniqueId}};
    }
    emit drivesChanged();
    // Keep the same drive selected if it is still present, else the first.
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

QVariantList DesktopBackend::drives() const { return m_allDrives; }

const Disk *DesktopBackend::diskForPath(const QString &path) const {
    for (const Disk &disk : m_diskList)
        if (DesktopStorage::nativePath(disk) == path)
            return &disk;
    return nullptr;
}

void DesktopBackend::setShowInternal(bool show) {
    if (show == m_showInternal)
        return;
    m_showInternal = show;
    emit drivesChanged();
}

void DesktopBackend::setDriveIndex(int index) {
    const QVariantList shown = drives();
    if (index < 0 || index >= shown.size() || index == m_driveIndex)
        return;
    m_driveIndex = index;
    m_drivePath = shown[index].toMap().value("path").toString();
    emit driveChanged();
}

QVariantMap DesktopBackend::drive() const {
    const QVariantList shown = drives();
    return m_driveIndex >= 0 && m_driveIndex < shown.size() ? shown[m_driveIndex].toMap() : QVariantMap();
}

// ---- image --------------------------------------------------------------

void DesktopBackend::setWindowsMode(bool on) {
    if (on == m_windowsMode)
        return;
    m_windowsMode = on;
    emit imageChanged();
}

void DesktopBackend::setImagePath(const QString &path) {
    m_image = ImageInfo::inspect(path);
    m_image.insert(OsDetect::fromNames(m_image.value("volumeLabel").toString(), m_image.value("name").toString()));
    m_windowsMode = m_image.value("windows").toBool() || m_image.value("os").toString() == "windows";
    m_hash.clear();
    emit imageChanged();
    emit hashChanged();
}

void DesktopBackend::setWindowsOptions(const QVariantMap &options) {
    if (options == m_windowsOptions)
        return;
    m_windowsOptions = options;
    emit windowsOptionsChanged();
}

QVariantList DesktopBackend::wingetCatalog() {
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

void DesktopBackend::computeHash() {
    const QString path = m_image.value("path").toString();
    if (path.isEmpty() || m_hashing)
        return;
    m_hashing = true;
    m_hash.clear();
    emit hashChanged();
    auto *thread = QThread::create([this, path, locker = std::make_shared<QEventLoopLocker>()] {
        QString error;
        const QString result = DesktopStorage::sha256(path, error);
        QMetaObject::invokeMethod(this, [this, result, path] {
            if (path != m_image.value("path").toString())
                return;
            m_hash = result.isEmpty() ? tr("Could not read the image") : result;
            m_hashing = false;
            emit hashChanged();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

// ---- file pickers -------------------------------------------------------

void DesktopBackend::chooseImage() {
    if (!m_picker)
        return;
    FilePicker::Request request;
    request.purpose = "image";
    request.title = tr("Choose a disk image");
    request.filterName = tr("Disk images");
    request.patterns = {"*.iso", "*.img", "*.raw", "*.bin", "*.dd", "*.dmg", "*.vhd", "*.vhdx"};
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    m_picker->pick(request);
}

void DesktopBackend::chooseFolder(const QString &purpose) {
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

void DesktopBackend::chooseBackupTarget() {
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

void DesktopBackend::chooseExtractTarget() {
    if (!m_picker || m_image.value("path").toString().isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "extract";
    request.directory = true;
    request.title = tr("Choose where to extract the image");
    request.startFolder = QFileInfo(m_image.value("path").toString()).path();
    m_picker->pick(request);
}

void DesktopBackend::chooseRecoverTarget() {
    if (!m_picker || drive().isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "recover";
    request.directory = true;
    request.title = tr("Choose a folder on ANOTHER disk for the recovered files");
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void DesktopBackend::chooseEfiTarget() {
    if (!m_picker || m_hackReport.isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "efibuild";
    request.directory = true;
    request.title = tr("Choose where to put the EFI folder");
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void DesktopBackend::choosePasswordFile() {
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

void DesktopBackend::chooseUnlockTarget() {
    if (!m_picker || m_passwordFile.value("path").toString().isEmpty())
        return;
    const QString source = m_passwordFile.value("path").toString();
    FilePicker::Request request;
    request.purpose = "unlock";
    request.save = true;
    request.title = tr("Save the unlocked copy");
    request.suggestedName = tr("%1 (unlocked).%2").arg(QFileInfo(source).completeBaseName(), QFileInfo(source).suffix());
    request.startFolder = QFileInfo(source).absolutePath();
    m_picker->pick(request);
}

void DesktopBackend::chooseMacosTarget(const QString &product) {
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

void DesktopBackend::picked(const QString &purpose, const QUrl &url) {
    const QString path = url.toLocalFile();
    if (path.isEmpty())
        return;
    if (purpose == "image")
        setImagePath(path);
    else if (purpose == "backup")
        runJob("backup", "read", [job = buildJob("backup", path)](const std::atomic_bool &c, auto progress) {
            return DesktopStorage::runAuthorizedJob(job, c, progress); });
    else if (purpose.startsWith("mac") && purpose != "macdownload")
        setMacFolder(purpose, path);
    else if (purpose == "extract")
        extractTo(path);
    else if (purpose == "recover")
        runJob("recover", "recover", [job = buildJob("rescue", path)](const std::atomic_bool &c, auto progress) {
            return DesktopStorage::runAuthorizedJob(job, c, progress); });
    else if (purpose == "password")
        setPasswordFileFrom(path);
    else if (purpose == "efibuild")
        buildEfi(path);
    else if (purpose == "unlock")
        unlockFile(path);
    else if (purpose == "macdownload")
        downloadMacos(m_pendingMacProduct, path);
}

// ---- macOS folders ------------------------------------------------------

void DesktopBackend::setMacFolder(const QString &purpose, const QString &path) {
    if (purpose == "macEfi") {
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

// ---- hardware scan / hackintosh ----------------------------------------

void DesktopBackend::scanHardware() {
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

void DesktopBackend::buildEfi(const QString &dir) {
    if (busy() || m_hackReport.isEmpty() || m_hackReport.value("verdict").toString() == "unsupported")
        return;
    m_efiResult.clear();
    emit efiResultChanged();
    const QVariantMap report = m_hackReport;
    const QVariantMap db = HackMatch::database();
    auto result = std::make_shared<EfiBuild::Outcome>();
    runJob("efibuild", "efibuild",
           [this, report, db, dir, result](const std::atomic_bool &cancelled, auto progress) -> QString {
               *result = EfiBuild::build(report, db, dir,
                   [this, &progress](const QString &stage, int percent, const QString &detail) {
                       progress(percent, 100);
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

// ---- macOS download -----------------------------------------------------

void DesktopBackend::listMacos() {
    if (m_macosListing)
        return;
    m_macosListing = true;
    emit macosReleasesChanged();
    auto *thread = QThread::create([this, locker = std::make_shared<QEventLoopLocker>()] {
        static std::atomic_bool never{false};
        const QList<MacosDownload::Release> list = MacosDownload::catalog(never);
        QVariantList releases, cache;
        for (const MacosDownload::Release &r : list) {
            releases << QVariantMap{{"product", r.product}, {"name", r.name}, {"version", r.version},
                                    {"build", r.build}, {"size", r.size}, {"sizeText", formatSize(r.size)}, {"date", r.date}};
            cache << QVariantMap{{"product", r.product}, {"url", r.url}, {"name", r.name},
                                 {"version", r.version}, {"size", r.size}};
        }
        QMetaObject::invokeMethod(this, [this, releases, cache] {
            m_macosReleases = releases;
            m_macosCache = cache;
            m_macosListing = false;
            emit macosReleasesChanged();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void DesktopBackend::downloadMacos(const QString &product, const QString &dir) {
    MacosDownload::Release release;
    for (const QVariant &v : m_macosCache) {
        const QVariantMap m = v.toMap();
        if (m.value("product").toString() == product) {
            release.product = product;
            release.url = m.value("url").toString();
            release.name = m.value("name").toString();
            release.version = m.value("version").toString();
            release.size = m.value("size").toLongLong();
        }
    }
    if (release.url.isEmpty() || busy())
        return;
    auto result = std::make_shared<MacosDownload::Outcome>();
    runJob("macdownload", "macdownload",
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

// ---- password tools -----------------------------------------------------

bool DesktopBackend::passwordToolsReady() const { return PasswordTools::available(); }

void DesktopBackend::setPasswordFileFrom(const QString &path) {
    const PasswordTools::Kind kind = PasswordTools::identify(path);
    const PasswordTools::Protection lock = PasswordTools::detectProtection(path);
    m_passwordFile = {{"path", path}, {"name", QFileInfo(path).fileName()}, {"type", kind.name},
                      {"supported", kind.supported}, {"locks", lock.what}, {"removable", lock.removable},
                      {"lockNote", lock.note}};
    m_recoveredPassword.clear();
    emit passwordChanged();
}

void DesktopBackend::recoverPassword(const QString &hintWords) {
    const QString file = m_passwordFile.value("path").toString();
    if (file.isEmpty() || busy())
        return;
    m_recoveredPassword.clear();
    emit passwordChanged();
    const QStringList hints = hintWords.split(QRegularExpression("[\\s,;\\n]+"), Qt::SkipEmptyParts);
    const QString workDir = QDir::tempPath() + "/gcp-usb-tools-pw-" + QString::number(QCoreApplication::applicationPid());
    auto result = std::make_shared<PasswordTools::Outcome>();
    runJob("password", "password", [file, hints, workDir, result](const std::atomic_bool &cancelled, auto progress) -> QString {
        *result = PasswordTools::recover(file, hints, workDir, cancelled, progress);
        if (!result->ok && !result->error.isEmpty())
            return result->error;
        return {};
    }, [this, result] {
        if (result->found) {
            m_recoveredPassword = result->password;
            m_detail = tr("Password found.");
        } else if (m_outcome == Succeeded) {
            m_outcome = Failed;
            m_detail = tr("No password from the dictionary opened the file. Try adding more hint words you might have used.");
        }
        emit passwordChanged();
        emit stateChanged();
    });
}

void DesktopBackend::unlockFile(const QString &outPath) {
    const QString file = m_passwordFile.value("path").toString();
    if (file.isEmpty() || busy())
        return;
    auto result = std::make_shared<PasswordTools::Outcome>();
    runJob("unlock", "unlock-file",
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

// ---- disk operations ----------------------------------------------------

DesktopStorage::Job DesktopBackend::buildJob(const QString &action, const QString &file, const QString &format,
                                             const QString &sourcePath) {
    DesktopStorage::Job job;
    job.action = action;
    job.file = file;
    job.format = format;
    if (const Disk *d = diskForPath(m_drivePath))
        job.disk = *d;
    if (!sourcePath.isEmpty())
        if (const Disk *s = diskForPath(sourcePath))
            job.source = *s;
    return job;
}

QVariantList DesktopBackend::localInstallers(const QString &family) const {
    QVariantList result;
    const bool apple = family == "macOS";
    const QDir dir(apple ? QString("/Applications") :
                   QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    const QStringList patterns = apple ? QStringList{"Install macOS *.app"} : QStringList{"*.iso", "*.img", "*.raw"};
    for (const auto &file : dir.entryInfoList(patterns, apple ? QDir::Dirs : QDir::Files, QDir::Name)) {
        const auto path = file.absoluteFilePath();
        if (apple) {
            if (!QFileInfo(path + "/Contents/Resources/createinstallmedia").isExecutable())
                continue;
        } else {
            const auto image = ImageInfo::inspect(path);
            const bool windows = image.value("windows").toBool()
                || OsDetect::fromNames(image.value("volumeLabel").toString(), file.fileName()).value("os") == "windows";
            if (windows != (family == "Windows") || (!windows && !image.value("hybrid").toBool()))
                continue;
        }
        result << QVariantMap{{"name", file.fileName()}, {"path", path}};
    }
    return result;
}

void DesktopBackend::selectInstaller(const QString &family, const QString &path) {
    if (busy())
        return;
    if (path.isEmpty()) {
        m_image.clear();
        m_hash.clear();
        m_windowsMode = false;
        emit hashChanged();
        emit imageChanged();
        return;
    }
    if (family != "macOS") {
        setImagePath(path);
        return;
    }
    m_windowsMode = false;
    m_hash.clear();
    m_image = {{"path", path}, {"kind", "apple"}, {"name", QFileInfo(path).fileName()},
               {"os", "macos"}, {"osName", "macOS"}, {"size", 0}};
    emit hashChanged();
    emit imageChanged();
}

void DesktopBackend::writeImage(bool verify) {
    Q_UNUSED(verify)
    const QString path = m_image.value("path").toString();
    if (path.isEmpty() || drive().isEmpty())
        return;
    const bool apple = m_image.value("kind") == "apple";
    auto job = buildJob(apple ? "apple-usb" : m_windowsMode ? "windows-usb" : "write", path);
    if (m_windowsMode)
        job.options = QString::fromLatin1(QJsonDocument(QJsonObject::fromVariantMap(m_windowsOptions))
                                            .toJson(QJsonDocument::Compact).toBase64());
    runJob("write", "write", [job](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    });
}

void DesktopBackend::formatDrive(const QString &table, const QString &fs, const QString &label) {
    if (drive().isEmpty() || (fs != "fat32" && fs != "exfat"))
        return;
    auto job = buildJob("format", label.trimmed(), fs == "fat32" ? "FAT32" : "exFAT");
    job.options = table.toUpper();
    runJob("format", "filesystem", [job](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    });
}

void DesktopBackend::cloneDrive(const QString &sourcePath, const QString &targetPath, bool verify) {
    Q_UNUSED(verify)
    if (sourcePath.isEmpty() || targetPath.isEmpty() || sourcePath == targetPath)
        return;
    const auto *target = diskForPath(targetPath);
    if (!target)
        return;
    auto job = buildJob("clone", {}, {}, sourcePath);
    job.disk = *target;
    runJob("clone", "clone", [job](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    });
}

void DesktopBackend::createMacUsb() {
    if (drive().isEmpty() || m_macEfi.isEmpty())
        return;
    const QString efi = m_macEfi;
    runJob("macusb", "mac-usb", [job = buildJob("mac-usb", efi)](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    });
}

void DesktopBackend::repairDrive() {
    if (drive().isEmpty())
        return;
    runJob("repair", "repair", [job = buildJob("repair")](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    });
}

void DesktopBackend::surfaceScan() {
    if (drive().isEmpty())
        return;
    const QString report = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                               .filePath("gcp-surface-scan.txt");
    QFile::remove(report);
    runJob("scan", "scan", [job = buildJob("scan", report)](const std::atomic_bool &c, auto progress) {
        return DesktopStorage::runAuthorizedJob(job, c, progress);
    }, [this, report] {
        QFile f(report);
        if (!f.open(QIODevice::ReadOnly))
            return;
        const QString text = QString::fromUtf8(f.readAll());
        f.close();
        QFile::remove(report);
        const QString body = text.section('|', 1);
        emit notice(body.isEmpty() ? text : body);
    });
}

void DesktopBackend::installTools() {
#if defined(Q_OS_MACOS)
    emit notice(tr("Install the recovery tools with Homebrew: open Terminal and run  "
                   "brew install testdisk john-jumbo  (TestDisk/PhotoRec recover files, "
                   "John recovers passwords). Get Homebrew first at brew.sh if you don't have it."));
#elif defined(Q_OS_WIN)
    emit notice(tr("Install the recovery tools from testdisk.org (TestDisk/PhotoRec) and "
                   "openwall.com/john (John the Ripper), then add them to your PATH."));
#else
    emit notice(tr("Install the recovery tools with your system's package manager (the "
                   "“testdisk” and “john” packages)."));
#endif
}

// ---- images (mount / extract) ------------------------------------------

void DesktopBackend::mountImage() {
    const QString path = m_image.value("path").toString();
    if (path.isEmpty())
        return;
    auto mounts = std::make_shared<QStringList>();
    runJob("mount", "mount", [path, mounts](const std::atomic_bool &, auto) {
        return DesktopStorage::mountImage(path, *mounts);
    }, [this, mounts] {
        refreshMountedImages();
        if (!mounts->isEmpty())
            openFolder(mounts->first());
    });
}

void DesktopBackend::unmountImage(const QString &loop) {
    // Here `loop` carries the image path (mountedImages stores it).
    runJob("unmount", "unmount", [loop](const std::atomic_bool &, auto) {
        return DesktopStorage::unmountImage(loop);
    }, [this] { refreshMountedImages(); });
}

void DesktopBackend::refreshMountedImages() {
    auto *thread = QThread::create([this, locker = std::make_shared<QEventLoopLocker>()] {
        const QVariantList images = DesktopStorage::attachedImages();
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

void DesktopBackend::extractTo(const QString &folder) {
    const QString image = m_image.value("path").toString();
    if (image.isEmpty() || folder.isEmpty())
        return;
    const QString compression = m_image.value("compression").toString();

    // A compressed image (.xz/.gz/.zst/.bz2) is streamed straight out to a raw
    // .img — portable, nothing privileged. This reuses the same decompressor
    // pipeline as the Linux edition.
    if (!compression.isEmpty()) {
        QString base = QFileInfo(image).fileName().section('.', 0, -2);
        QString target = folder + "/" + base;
        if (!target.contains(QRegularExpression("\\.(img|iso|raw|bin)$",
                                                QRegularExpression::CaseInsensitiveOption)))
            target += ".img";
        const QStringList command = ImageInfo::decompressor(compression, image);
        runJob("extract", "decompress", [command, target](const std::atomic_bool &cancelled, auto progress) {
            return ImageTools::decompress(command, target, cancelled, progress);
        }, [this, folder] { openFolder(folder); });
        return;
    }

    // An ISO/IMG is attached read-only with hdiutil and its file systems are
    // copied out as the user — no root, and the image is never written to.
    QString base = QFileInfo(image).completeBaseName();
    QString target = folder + "/" + base;
    for (int n = 2; QFileInfo::exists(target); ++n)
        target = folder + "/" + base + "-" + QString::number(n);
    runJob("extract", "extract", [image, target](const std::atomic_bool &cancelled, auto progress) -> QString {
        QStringList mounts;
        const QString error = DesktopStorage::mountImage(image, mounts);
        if (!error.isEmpty())
            return error;
        if (mounts.isEmpty())
            return QObject::tr("The image holds no file system that can be read here.");
        QString copyError;
        for (int i = 0; i < mounts.size() && copyError.isEmpty(); ++i) {
            const QString dest = mounts.size() == 1 ? target
                                 : target + "/" + QFileInfo(mounts[i]).fileName();
            copyError = ImageTools::copyTree(mounts[i], dest, cancelled, progress);
        }
        // Always let the image go again, even if the copy failed or was cancelled.
        DesktopStorage::unmountImage(image);
        return copyError;
    }, [this, target] { openFolder(target); });
}

// ---- EFI ----------------------------------------------------------------

void DesktopBackend::openOpenCoreEfi() {
    for (const auto &entry : m_efiPartitions) {
        const auto part = entry.toMap();
        if (!part.value("system").toBool())
            continue;
        const auto mount = part.value("mountpoint").toString();
        if (mount.isEmpty()) {
            mountPartition(part.value("path").toString());
            return;
        }
        if (!OpenCore::resolveEfi(mount).isEmpty()) {
            emit efiMounted(mount);
            return;
        }
    }
    for (const QVariant &v : m_efiPartitions) {
        const QString mount = v.toMap().value("mountpoint").toString();
        if (!mount.isEmpty() && !OpenCore::resolveEfi(mount).isEmpty()) {
            emit efiMounted(mount);
            return;
        }
    }
    // Fall back to an external EFI when no system EFI is available.
    for (const QVariant &v : m_efiPartitions) {
        if (v.toMap().value("mountpoint").toString().isEmpty()) {
            mountPartition(v.toMap().value("path").toString());
            return;
        }
    }
    emit notice(tr("No OpenCore EFI was found on the drives. Mount an EFI partition and open it from the list above."));
}

void DesktopBackend::mountPartition(const QString &path) {
    if (m_busy)
        return;
    for (const QVariant &value : m_efiPartitions) {
        const QVariantMap part = value.toMap();
        if (part.value("path").toString() != path)
            continue;
        DesktopStorage::Job job;
        job.file = path;
        if (part.value("system").toBool()) {
            job.action = "efi-system";  // the helper re-derives the boot disk
        } else {
            const Disk *d = diskForPath(part.value("drive").toString());
            if (!d)
                return;
            job.action = "efi";
            job.disk = *d;
        }
#ifdef Q_OS_MACOS
        // A slow, unrelated external drive must not delay opening the mounted EFI.
        auto mount = std::make_shared<QString>();
        runJob("efi", "efi", [job, mount](const std::atomic_bool &c, auto progress) {
            const auto error = DesktopStorage::runAuthorizedJob(job, c, progress);
            return error.isEmpty() ? DesktopStorage::mountedMacEfi(job.file, *mount) : error;
        }, [this, mount] {
            if (m_outcome != Succeeded)
                return;
            const auto folder = QDir(*mount).filePath("EFI");
            openFolder(QDir(folder).exists() ? folder : *mount);
            if (!OpenCore::resolveEfi(*mount).isEmpty())
                emit efiMounted(*mount);
        });
#else
        runJob("efi", "efi", [job](const std::atomic_bool &c, auto progress) {
            return DesktopStorage::runAuthorizedJob(job, c, progress);
        }, [this, path] {
            if (m_outcome == Succeeded)
                m_openAfterRefresh = path;
        });
#endif
        return;
    }
}

void DesktopBackend::mountAndOpen(const QString &path) { mountPartition(path); }

void DesktopBackend::unmountPartition(const QString &path) {
#ifdef Q_OS_MACOS
    for (const auto &value : m_efiPartitions) {
        const auto part = value.toMap();
        if (part.value("path") != path || part.value("system").toBool())
            continue;
        if (const auto *disk = diskForPath(part.value("drive").toString())) {
            DesktopStorage::Job job{"efi-unmount", *disk, {}, path};
            runJob("efi", "unmount", [job](const std::atomic_bool &c, auto progress) {
                return DesktopStorage::runAuthorizedJob(job, c, progress);
            });
        }
        return;
    }
#else
    Q_UNUSED(path)
    refreshDrives();
#endif
}

// ---- simple actions -----------------------------------------------------

void DesktopBackend::eject() {
    const QString path = drive().value("path").toString();
    const Disk *d = diskForPath(path);
    if (!d)
        return;
    const Disk disk = *d;
    runJob("eject", "unmount", [disk](const std::atomic_bool &, auto) {
        return DesktopStorage::eject(disk);
    }, [this] { refreshDrives(); });
}

void DesktopBackend::copyText(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void DesktopBackend::openFolder(const QString &path) { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); }

void DesktopBackend::dismissOutcome() {
    m_outcome = None;
    m_detail.clear();
    m_progress = 0;
    emit stateChanged();
}

void DesktopBackend::cancel() {
    if (m_cancel)
        *m_cancel = true;
}

QString DesktopBackend::formatSize(qint64 bytes) const {
    const QLocale locale;
    if (bytes >= 1000LL * 1000 * 1000)
        return tr("%1 GB").arg(locale.toString(bytes / 1e9, 'f', 1));
    if (bytes >= 1000LL * 1000)
        return tr("%1 MB").arg(locale.toString(bytes / 1e6, 'f', 0));
    return tr("%1 KB").arg(locale.toString(qMax<qint64>(1, bytes / 1000)));
}

// ---- job runner ---------------------------------------------------------

void DesktopBackend::runJob(const QString &operation, const QString &stage,
                            std::function<QString(const std::atomic_bool &, std::function<void(qint64, qint64)>)> work,
                            std::function<void()> after) {
    if (m_busy)
        return;
    m_busy = true;
    m_operation = operation;
    m_stage = stage;
    m_progress = -1;
    m_bytes = 0;
    m_speed = 0;
    m_remaining = -1;
    m_outcome = None;
    m_detail.clear();
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_clock.start();
    emit stateChanged();
    auto cancel = m_cancel;
    auto *thread = QThread::create([this, work, after, cancel, locker = std::make_shared<QEventLoopLocker>()] {
        const QString error = work(*cancel, [this](qint64 done, qint64 total) {
            QMetaObject::invokeMethod(this, [this, done, total] { jobProgress(done, total); }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(this, [this, error, after] {
            m_busy = false;
            m_cancel.reset();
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
            refreshDrives();
            if (after)
                after();
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void DesktopBackend::jobProgress(qint64 done, qint64 total) {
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

QString DesktopBackend::status() const {
    if (m_stage == "efi") return "Montando e abrindo a EFI…";
    if (m_stage == "write") return tr("Writing the image…");
    if (m_stage == "clone") return tr("Cloning the disk…");
    if (m_stage == "read") return tr("Reading the drive…");
    if (m_stage == "filesystem") return tr("Creating the file system…");
    if (m_stage == "mount") return tr("Mounting the image…");
    if (m_stage == "unmount") return tr("Unmounting…");
    if (m_stage == "recover") return tr("Recovering files…");
    if (m_stage == "password") return tr("Trying the dictionary…");
    if (m_stage == "unlock-file") return tr("Removing the protection…");
    if (m_stage == "macdownload") return tr("Downloading macOS from Apple…");
    if (m_stage == "efibuild") return m_detail.isEmpty() ? tr("Building the EFI folder…") : m_detail;
    if (m_outcome == Succeeded) return tr("Done. The drive is ready.");
    if (m_outcome == Failed) return tr("The operation failed.");
    if (m_outcome == Cancelled) return tr("Cancelled. The drive may be incomplete: format it before use.");
    return tr("Ready");
}
