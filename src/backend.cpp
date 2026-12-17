#include "backend.h"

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

Backend::Backend(FilePicker *picker, bool live, QObject *parent)
    : QObject(parent), m_picker(picker), m_live(live) {
    m_launcher = {"pkexec", QCoreApplication::applicationFilePath()};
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

void Backend::setImagePath(const QString &path) {
    m_image = ImageInfo::inspect(path);
    m_windowsMode = m_image.value("windows").toBool();
    m_hash.clear();
    emit imageChanged();
    emit hashChanged();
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
    m_outcome = None;
    m_detail.clear();
    m_error.clear();
    m_done = false;
    m_buffer.clear();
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
            m_clock.restart();
            m_bytes = 0;
        } else if (word == "PROGRESS") {
            const qint64 done = rest.section(' ', 0, 0).toLongLong(), total = rest.section(' ', 1, 1).toLongLong();
            const double seconds = m_clock.elapsed() / 1000.0;
            m_speed = seconds > 0.5 ? done / seconds : 0;
            m_bytes = done;
            m_progress = total > 0 ? qBound(0.0, double(done) / double(total), 1.0) : -1;
        } else if (word == "ERROR") {
            m_error = rest;
        } else if (word == "SHA256") {
            m_detail = "SHA-256: " + rest;
        } else if (word == "DONE") {
            m_done = true;
        } else if (word == "CANCELLED") {
            m_outcome = Cancelled;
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

void Backend::unmountPartition(const QString &path) { runUdisks({"unmount", "-b", path}); }

void Backend::runUdisks(const QStringList &arguments, const QString &efiPath) {
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this, [this, process, efiPath](int code) {
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        if (code != 0) {
            emit notice(output.isEmpty() ? tr("The disk service refused the request") : output);
        } else if (!efiPath.isEmpty()) {
            // "Mounted /dev/sdb1 at /run/media/user/EFI"
            const QString mountpoint = output.section(" at ", 1).trimmed().remove(QRegularExpression("\\.$"));
            if (!mountpoint.isEmpty())
                emit efiMounted(mountpoint);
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
