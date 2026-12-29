#include "operations.h"
#include "imageinfo.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QStorageInfo>
#include <algorithm>
#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#elif defined(Q_OS_MACOS)
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace DesktopStorage {
Result runLong(const QString &program, const QStringList &args) {
    QProcess process;
    process.start(program, args);
    if (!process.waitForStarted() || !process.waitForFinished(-1))
        return {{}, process.errorString()};
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        QString error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (error.isEmpty())
            error = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
        return {{}, error.isEmpty() ? QStringLiteral("Operação recusada pelo sistema.") : error};
    }
    return {process.readAllStandardOutput(), {}};
}

static bool matches(const Disk &disk, const QList<Disk> &inventory) {
    if (disk.uniqueId.isEmpty() || disk.size <= 0)
        return false;
    for (const auto &item : inventory)
        if (disk.id == item.id && disk.uniqueId == item.uniqueId && disk.size == item.size
            && disk.name == item.name)
            return true;
    return false;
}

QString validate(const Job &job, const QList<Disk> &inventory) {
    // The only action permitted on the internal startup disk: it just mounts
    // that disk's EFI partition (reversible) and re-derives the disk itself, so
    // it needs no match against the external inventory and can harm nothing.
    if (job.action == "efi-system")
        return {};
    if (!matches(job.disk, inventory))
        return "Disco ausente ou identidade alterada. Atualize a lista.";
    if (job.action == "clone") {
        if (!matches(job.source, inventory) || job.source.id == job.disk.id
            || job.source.uniqueId == job.disk.uniqueId)
            return "Escolha dois discos externos distintos e conectados.";
        if (job.disk.size < job.source.size)
            return "O destino é menor que a origem.";
    } else if (job.action == "format") {
        QStringList formats{"exFAT", "FAT32"};
#ifdef Q_OS_WIN
        formats << "NTFS";
#endif
        if (!formats.contains(job.format))
            return "Formato inválido.";
    } else if (job.action == "write") {
        QFileInfo info(job.file);
        const auto image = ImageInfo::inspect(job.file);
        if (!info.isAbsolute() || !info.isFile() || !info.isReadable() || info.size() <= 0 || info.size() > job.disk.size
            || info.size() % 512 || !image.value("compression").toString().isEmpty()
            || !QStringList{"img", "iso", "raw", "bin", "dd"}.contains(info.suffix().toLower()))
            return "Escolha uma imagem bruta ou ISO legível que caiba no destino e tenha setores completos.";
    } else if (job.action == "backup" || job.action == "rescue") {
        if (!QDir::isAbsolutePath(job.file) || !job.file.endsWith(".img", Qt::CaseInsensitive)
            || QFileInfo::exists(job.file))
            return "Escolha um arquivo .img novo.";
        if (QStorageInfo(QFileInfo(job.file).absolutePath()).bytesAvailable() < job.disk.size)
            return "Espaço insuficiente para a imagem.";
    } else if (job.action == "apple-usb") {
        if (job.disk.size < 32000000000LL)
            return "Use um pendrive de pelo menos 32 GB.";
    } else if (job.action == "mac-usb") {
        QFileInfo efi(job.file);
        if (!efi.isAbsolute() || !efi.isDir() || !efi.isReadable())
            return "Escolha a pasta EFI do OpenCore.";
    } else if (job.action == "windows-usb") {
        QFileInfo iso(job.file);
        if (!iso.isAbsolute() || !iso.isFile() || !iso.isReadable() || iso.size() <= 0
            || iso.suffix().compare("iso", Qt::CaseInsensitive) != 0)
            return "Escolha uma ISO do Windows Setup.";
        if (iso.size() > job.disk.size)
            return "O pendrive é menor que a ISO.";
    } else if (job.action == "scan") {
        // The scan writes its report to this path; it reads the disk only.
        if (!QDir::isAbsolutePath(job.file))
            return "Caminho de relatório inválido.";
    } else if (job.action != "efi" && job.action != "efi-unmount" && job.action != "repair") {
        return "Operação desconhecida.";
    }
    if (job.action == "backup" || job.action == "rescue" || job.action == "write" || job.action == "windows-usb" || job.action == "mac-usb") {
        const auto folder = QFileInfo(job.file).absoluteDir().canonicalPath();
        if (folder.isEmpty() || QFileInfo(job.file).isSymLink())
            return "Caminho de arquivo inválido.";
        for (const auto &item : inventory) {
            if (item.id != job.disk.id)
                continue;
            for (const auto &volume : item.volumes)
                if (QStorageInfo(folder).device() == QStorageInfo(volume).device())
                    return "Salve a imagem em outro disco.";
        }
    }
    return {};
}

QString copyVerified(QIODevice &input, QIODevice &output, qint64 bytes, QIODevice *badRanges) {
    if (bytes <= 0 || &input == &output)
        return "Origem inválida.";
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    QCryptographicHash expected(QCryptographicHash::Sha256);
    qint64 lost = 0;
    for (qint64 pos = 0; pos < bytes;) {
        qint64 count = qMin<qint64>(buffer.size(), bytes - pos);
        if (input.read(buffer.data(), count) != count) {
            if (!badRanges)
                return QString("Erro de leitura no byte %1.").arg(pos);
            // Retry in smaller units so one bad sector does not cost an entire MiB.
            for (qint64 i = 0; i < count; i += 4096) {
                const auto length = qMin<qint64>(4096, count - i);
                if (input.seek(pos + i) && input.read(buffer.data() + i, length) == length)
                    continue;
                std::fill_n(buffer.data() + i, length, '\0');
                const auto line = QByteArray::number(pos + i) + "," + QByteArray::number(length) + "\n";
                if (badRanges->write(line) != line.size())
                    return "Erro ao registrar setores ilegíveis.";
                lost += length;
            }
            if (pos + count < bytes && !input.seek(pos + count))
                return "O disco não responde. A imagem está incompleta.";
        }
        expected.addData(QByteArrayView(buffer.constData(), count));
        if (output.write(buffer.constData(), count) != count)
            return QString("Erro de gravação no byte %1. %2").arg(pos).arg(output.errorString());
        pos += count;
    }
    if (auto *file = qobject_cast<QFile *>(&output); file && !file->flush())
        return file->errorString();
    if (!output.seek(0))
        return "Falha ao iniciar a verificação.";
    QCryptographicHash actual(QCryptographicHash::Sha256);
    for (qint64 pos = 0; pos < bytes;) {
        const auto count = qMin<qint64>(buffer.size(), bytes - pos);
        if (output.read(buffer.data(), count) != count)
            return "Falha ao reler o destino.";
        actual.addData(QByteArrayView(buffer.constData(), count));
        pos += count;
    }
    if (expected.result() != actual.result())
        return "A verificação SHA-256 falhou.";
    if (lost)
        return QString("Recuperação parcial. %1 bytes ilegíveis foram preenchidos com zeros. Consulte o CSV.").arg(lost);
    return {};
}

#ifdef Q_OS_WIN
class VolumeLocks {
    QList<HANDLE> handles;
public:
    ~VolumeLocks() {
        for (HANDLE h : handles)
            CloseHandle(h);
    }
    bool acquire(const Disk &disk) {
        for (const auto &mount : disk.volumes) {
            QString path = "\\\\.\\" + mount.left(2);
            HANDLE h = CreateFileW(path.toStdWString().c_str(), GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return false;
            handles << h;
            DWORD returned = 0;
            for (DWORD code : {FSCTL_LOCK_VOLUME, FSCTL_DISMOUNT_VOLUME})
                if (!DeviceIoControl(h, code, nullptr, 0, nullptr, 0, &returned, nullptr))
                    return false;
        }
        return true;
    }
};
#endif

bool openDevice(QFile &file, const Disk &disk, bool writable) {
    const auto mode = (writable ? QIODevice::ReadWrite : QIODevice::ReadOnly)
        | QIODevice::Unbuffered | QIODevice::ExistingOnly;
#ifdef Q_OS_WIN
    HANDLE handle = CreateFileW(nativePath(disk).toStdWString().c_str(),
        writable ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_BINARY | (writable ? _O_RDWR : _O_RDONLY));
    if (fd < 0) {
        CloseHandle(handle);
        return false;
    }
    if (file.open(fd, mode, QFileDevice::AutoCloseHandle))
        return true;
    _close(fd);
    return false;
#else
    file.setFileName(nativePath(disk));
    return file.open(mode);
#endif
}

// Reads the whole device without writing to it, counting sectors that cannot be
// read, and leaves a short report at `reportPath` for the app to show.
static QString scanSurface(const Disk &disk, const QString &reportPath) {
#if defined(Q_OS_MACOS)
    prepareDisk(disk); // unmount volumes so reads are not disturbed
#endif
    QFile device;
    if (!openDevice(device, disk, false))
        return "Não foi possível abrir o disco para leitura.";
    const qint64 total = disk.size;
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    qint64 badBytes = 0, badRuns = 0;
    for (qint64 pos = 0; pos < total;) {
        const qint64 count = qMin<qint64>(buffer.size(), total - pos);
        if (device.read(buffer.data(), count) != count) {
            // Narrow down which 4 KiB blocks are unreadable.
            bool inRun = false;
            for (qint64 i = 0; i < count; i += 4096) {
                const qint64 length = qMin<qint64>(4096, count - i);
                const bool ok = device.seek(pos + i) && device.read(buffer.data(), length) == length;
                if (!ok) {
                    badBytes += length;
                    if (!inRun) { badRuns++; inRun = true; }
                } else {
                    inRun = false;
                }
            }
            if (pos + count < total && !device.seek(pos + count))
                return "O disco parou de responder durante a leitura.";
        }
        pos += count;
    }
    device.close();

    QFile report(reportPath);
    if (report.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString text = badBytes == 0
            ? QStringLiteral("OK|Varredura concluída. Todo o disco (%1 bytes) foi lido sem erros.")
                  .arg(total)
            : QStringLiteral("WARN|%1 bytes ilegíveis em %2 região(ões). Faça backup do que der e substitua o disco.")
                  .arg(badBytes).arg(badRuns);
        report.write(text.toUtf8());
        report.close();
#if defined(Q_OS_MACOS)
        struct stat console{};
        if (::stat("/dev/console", &console) == 0 && console.st_uid != 0)
            ::chown(reportPath.toLocal8Bit().constData(), console.st_uid, console.st_gid);
#endif
    }
    return {};
}

static QString perform(Job job) {
    QString error;
    auto inventory = externalDisks(error);
    if (!error.isEmpty())
        return error;
    error = validate(job, inventory);
    if (!error.isEmpty())
        return error;
    for (const auto &disk : inventory) {
        if (disk.id == job.disk.id)
            job.disk = disk;
        if (disk.id == job.source.id)
            job.source = disk;
    }
#ifdef Q_OS_WIN
    if (job.action == "format")
        return formatWindows(job);
    if (job.action == "efi" || job.action == "efi-system" || job.action == "efi-unmount")
        return changeWindowsEfi(job);
#elif defined(Q_OS_MACOS)
    if (job.action == "efi-system")
        return mountSystemEfi(job.file);
    if (job.action == "apple-usb")
        return installMac(job);
    if (job.action == "format")
        return formatMac(job);
    if (job.action == "efi" || job.action == "efi-unmount")
        return changeMacEfi(job.disk, job.file, job.action == "efi");
#endif
    if (job.action == "format")
        return formatExternal(job.disk, job.format);
    if (job.action == "efi")
        return mountEfi(job.disk);
    if (job.action == "efi-system")
        return mountSystemEfi();
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    if (job.action == "repair")
        return repairDisk(job.disk);
    if (job.action == "mac-usb")
        return createOpenCoreUsb(job.disk, job.file);
    if (job.action == "windows-usb")
        return createWindowsUsb(job.disk, job.file, job.options);
#else
    if (job.action == "repair" || job.action == "mac-usb" || job.action == "windows-usb")
        return "Disponível no macOS e no Windows.";
#endif
    if (job.action == "apple-usb" || job.action == "efi-unmount")
        return "Disponível apenas no macOS.";
    if (job.action == "scan")
        return scanSurface(job.disk, job.file);

    const bool backup = job.action == "backup" || job.action == "rescue";
    QFile input, output, log;
    if (job.action == "write") {
        input.setFileName(job.file);
        if (!input.open(QIODevice::ReadOnly))
            return input.errorString();
    }
    QList<Disk> involved{job.disk};
    if (job.action == "clone")
        involved << job.source;
#ifdef Q_OS_WIN
    VolumeLocks locks;
#endif
    for (const auto &disk : involved) {
#ifdef Q_OS_WIN
        if (!locks.acquire(disk))
            return "Não foi possível bloquear os volumes. Feche arquivos e janelas da unidade.";
#elif defined(Q_OS_MACOS)
        error = prepareDisk(disk);
        if (!error.isEmpty())
            return error;
#else
        return "Requer Windows ou macOS.";
#endif
    }
    inventory = externalDisks(error);
    if (!error.isEmpty() || !matches(job.disk, inventory)
        || (job.action == "clone" && !matches(job.source, inventory)))
        return "Disco desconectado ou alterado.";
    if (job.action != "write" && !openDevice(input, backup ? job.disk : job.source, false))
        return "Não foi possível abrir a origem para leitura.";
    const qint64 bytes = backup ? job.disk.size : job.action == "clone" ? job.source.size : input.size();
    if (bytes <= 0 || bytes > job.disk.size)
        return "Tamanho incompatível.";
    if (backup) {
        output.setFileName(job.file + ".partial");
        if (!output.open(QIODevice::ReadWrite | QIODevice::NewOnly))
            return output.errorString();
        if (job.action == "rescue") {
            log.setFileName(job.file + ".csv");
            if (!log.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                output.remove();
                return log.errorString();
            }
        }
    } else if (!openDevice(output, job.disk, true)) {
        return "Não foi possível abrir o destino para gravação.";
    }
#ifdef Q_OS_MACOS
    if (backup) {
        // Backups created through osascript must be private to the requesting user.
        struct stat console{};
        if (::stat("/dev/console", &console) != 0 || console.st_uid == 0)
            return "Não foi possível identificar o usuário da sessão.";
        for (QFile *file : {&output, &log}) {
            if (file->isOpen() && (::fchmod(file->handle(), 0600) != 0
                || ::fchown(file->handle(), console.st_uid, console.st_gid) != 0))
                return "Não foi possível definir o proprietário da imagem.";
        }
    }
#endif
    error = copyVerified(input, output, bytes, log.isOpen() ? &log : nullptr);
    if (log.isOpen() && !log.flush())
        return "O registro dos setores ilegíveis está incompleto.";
    if (backup && (error.isEmpty() || error.startsWith("Recuperação parcial"))) {
        output.close();
        if (!output.rename(job.file))
            return "A imagem verificada ficou em " + output.fileName();
    }
    return error;
}

Unattend::Options windowsAnswers(const QString &optionsJson) {
    const auto obj = QJsonDocument::fromJson(QByteArray::fromBase64(optionsJson.toLatin1())).object();
    Unattend::Options options;
    options.bypassRequirements = obj.value("bypass").toBool();
    options.bypassOnlineAccount = obj.value("online").toBool();
    options.localAccount = obj.value("user").toString().left(20);
    options.skipPrivacy = obj.value("privacy").toBool();
    options.disableBitLocker = obj.value("bitlocker").toBool();
    if (obj.value("regional").toBool()) {
        QString code = QLocale::system().name();
        options.locale = code.replace('_', '-');
    }
    for (const QJsonValue &app : obj.value("apps").toArray())
        if (!app.toString().isEmpty())
            options.wingetApps << app.toString();
    return options;
}

static QJsonObject describe(const Disk &disk) {
    return {{"id", disk.id}, {"name", disk.name}, {"size", disk.size}, {"uid", disk.uniqueId}};
}

int helper(const QString &encoded) {
    const auto request = QJsonDocument::fromJson(QByteArray::fromBase64(encoded.toLatin1())).object();
    auto decode = [](QJsonObject obj) {
        return Disk{obj["id"].toString(), obj["name"].toString(), obj["size"].toInteger(),
                    {}, obj["uid"].toString()};
    };
    Job job{request["action"].toString(), decode(request["disk"].toObject()),
            decode(request["source"].toObject()), request["file"].toString(),
            request["format"].toString(), request["options"].toString()};
#ifdef Q_OS_MACOS
    ::umask(0077);
#endif
    const auto error = perform(job);
    if (!error.isEmpty()) {
#ifdef Q_OS_WIN
        MessageBoxW(nullptr, error.toStdWString().c_str(), L"GCP-USB-TOOLS", MB_OK | MB_ICONWARNING);
#else
        fprintf(stderr, "%s\n", qUtf8Printable(error));
#endif
        return 1;
    }
    return 0;
}

// How long the elevated helper may run before we stop waiting for it. Copy jobs
// move an unknown amount of data, so they are never bounded; the quick metadata
// operations are, so a stuck device can never freeze the app forever. The user
// can always cancel sooner. Values are generous enough to absorb the time spent
// typing the administrator password into the authorization dialog.
static int actionTimeoutMs(const QString &action) {
    if (action == "format" || action == "efi" || action == "efi-system")
        return 9 * 60 * 1000;      // erase/mount: seconds in practice
    if (action == "mac-usb")
        return 15 * 60 * 1000;     // format + copy an EFI folder
    if (action == "repair")
        return 30 * 60 * 1000;     // file-system repair of a large volume
    return 0;                      // write/clone/backup/rescue/scan: unbounded
}

#ifdef Q_OS_MACOS
// Runs the elevated helper through osascript so macOS shows its own password
// dialog, while staying responsive to Cancel and to a timeout. Terminating
// osascript dismisses the dialog and ends the authorized session; the helper
// bounds its own privileged child (see formatExternal/repairDisk) so nothing
// started as root is left running once we stop waiting here.
static QString runAuthorizedMac(const QString &exe, const QString &data,
                                const std::atomic_bool &cancelled, int timeoutMs) {
    QProcess process;
    process.start("/usr/bin/osascript", {"-e", "on run args", "-e",
        "do shell script (quoted form of (item 1 of args) & \" --disk-job \" & quoted form of (item 2 of args)) with administrator privileges",
        "-e", "end run", exe, data});
    if (!process.waitForStarted(30000))
        return process.errorString().isEmpty()
                   ? QStringLiteral("Não foi possível solicitar autorização.")
                   : process.errorString();
    QElapsedTimer timer;
    timer.start();
    auto stop = [&process](const QString &result) {
        process.terminate();
        if (!process.waitForFinished(3000))
            process.kill();
        process.waitForFinished(3000);
        return result;
    };
    while (!process.waitForFinished(200)) {
        if (process.state() == QProcess::NotRunning)
            break;
        if (cancelled.load())
            return stop(QStringLiteral("cancelled"));
        if (timeoutMs > 0 && timer.hasExpired(timeoutMs))
            return stop(QStringLiteral(
                "A operação excedeu o tempo limite. Verifique se o dispositivo "
                "ainda está conectado e acessível e tente novamente."));
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString stderrText = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (stderrText.contains("User canceled") || stderrText.contains("-128"))
            return QStringLiteral("Autorização cancelada.");
        return stderrText.isEmpty()
                   ? QStringLiteral("Operação incompleta. Confira o aviso do sistema.")
                   : stderrText;
    }
    return {};
}
#endif

QString runAuthorizedJob(const Job &job, const std::atomic_bool &cancelled,
                         const std::function<void(qint64, qint64)> &progress) {
    if (cancelled.load())
        return QStringLiteral("cancelled");
    if (progress)
        progress(0, 0);  // indeterminate: the elevated step runs as one block
#ifdef Q_OS_MACOS
    if (job.action == "format")
        return formatInUserSession(job, cancelled);
    if (job.action == "efi" || job.action == "efi-system" || job.action == "efi-unmount")
        return efiInUserSession(job, cancelled, [](const QString &program, const QStringList &args) {
            if (program == "/usr/bin/osascript")
                return executeTimed(program, args, 120000);
            return execute(program, args);
        });
    const QJsonObject request{{"action", job.action}, {"disk", describe(job.disk)},
        {"source", describe(job.source)}, {"file", job.file}, {"format", job.format}, {"options", job.options}};
    const QString data = QString::fromLatin1(
        QJsonDocument(request).toJson(QJsonDocument::Compact).toBase64());
    return runAuthorizedMac(QCoreApplication::applicationFilePath(), data, cancelled,
                            actionTimeoutMs(job.action));
#else
    (void)actionTimeoutMs;
    return runAuthorized(job);
#endif
}

QString runAuthorized(const Job &job) {
    const QJsonObject request{{"action", job.action}, {"disk", describe(job.disk)},
        {"source", describe(job.source)}, {"file", job.file}, {"format", job.format}, {"options", job.options}};
    const QString data = QString::fromLatin1(QJsonDocument(request).toJson(QJsonDocument::Compact).toBase64());
    const auto exe = QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    const auto path = QDir::toNativeSeparators(exe).toStdWString();
    const auto args = ("--disk-job " + data).toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = path.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_NORMAL;
    if (!ShellExecuteExW(&info))
        return "Autorização cancelada ou indisponível.";
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code == 0 ? QString() : QStringLiteral("Operação incompleta. Confira o aviso do sistema.");
#elif defined(Q_OS_MACOS)
    return runLong("/usr/bin/osascript", {"-e", "on run args", "-e",
        "do shell script (quoted form of (item 1 of args) & \" --disk-job \" & quoted form of (item 2 of args)) with administrator privileges",
        "-e", "end run", exe, data}).error;
#else
    return "Requer Windows ou macOS.";
#endif
}
}
