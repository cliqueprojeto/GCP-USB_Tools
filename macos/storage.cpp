#include "operations.h"
#ifdef Q_OS_MACOS
#include <IOKit/IOKitLib.h>
#include <IOKit/IOBSD.h>
#endif
#include "plist.h"
#include "imagetools.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSet>
#include <QThread>
#include <QVariantList>
#include <atomic>

namespace DesktopStorage {
static const QString diskutil = QStringLiteral("/usr/sbin/diskutil");

static QVariantMap dictionary(const Result &result, QString &error) {
    error = result.error;
    if (!error.isEmpty())
        return {};
    const auto map = Plist::parse(result.output, &error).toMap();
    if (map.isEmpty() && error.isEmpty())
        error = "Resposta inválida do macOS.";
    return map;
}

static QString parentDisk(const QString &device) {
    static const QRegularExpression pattern(R"(^(disk[0-9]+)(?:s[0-9]+)*$)");
    return pattern.match(device).captured(1);
}

static QString registryIdentity(const QString &id) {
    QString identityText;
#ifdef Q_OS_MACOS
    // The registry entry changes when a device is unplugged and its BSD name reused.
    auto media = IOServiceGetMatchingService(kIOMainPortDefault,
        IOBSDNameMatching(kIOMainPortDefault, 0, id.toUtf8().constData()));
    if (media) {
        uint64_t identity = 0;
        if (IORegistryEntryGetRegistryEntryID(media, &identity) == KERN_SUCCESS)
            identityText = QString::number(identity);
        IOObjectRelease(media);
    }
#endif
    return identityText;
}

static QList<Disk> inventory(QString &error, const Command &run, const QString &target,
                             const std::function<QString(const QString &)> &identityOf) {
    const auto root = dictionary(run(diskutil, {"info", "-plist", "/"}), error);
    if (!error.isEmpty())
        return {};
    QSet<QString> protectedDisks{parentDisk(root.value("DeviceIdentifier").toString())};
    auto stores = root.value("APFSPhysicalStores").toList();
    if (stores.isEmpty() && root.contains("APFSContainerReference")) {
        const auto containers = dictionary(run(diskutil, {"apfs", "list", "-plist"}), error);
        if (!error.isEmpty())
            return {};
        for (const auto &item : containers.value("Containers").toList()) {
            const auto container = item.toMap();
            if (container.value("ContainerReference") == root.value("APFSContainerReference"))
                stores = container.value("PhysicalStores").toList();
        }
    }
    for (const auto &store : stores) {
        const auto fields = store.toMap();
        protectedDisks.insert(parentDisk(fields.value("APFSPhysicalStore", fields.value("DeviceIdentifier")).toString()));
    }

    // The startup snapshot can be on a synthesized APFS device backed by
    // several physical disks. Never guess its backing disk from the number.
    const bool apfs = root.contains("APFSContainerReference")
        || root.value("FilesystemType").toString().compare("apfs", Qt::CaseInsensitive) == 0;
    if (protectedDisks.contains(QString()) || (apfs && stores.isEmpty())) {
        error = "Não foi possível identificar o disco de inicialização.";
        return {};
    }

    const auto list = dictionary(run(diskutil, {"list", "-plist", "external", "physical"}), error);
    if (!error.isEmpty())
        return {};
    QList<Disk> disks;
    for (const auto &entry : list.value("AllDisksAndPartitions").toList()) {
        const auto record = entry.toMap();
        const QString id = record.value("DeviceIdentifier").toString();
        if (id.isEmpty() || parentDisk(id) != id || protectedDisks.contains(id)
            || (!target.isEmpty() && id != target))
            continue;
        const auto info = dictionary(run(diskutil, {"info", "-plist", id}), error);
        if (!error.isEmpty())
            return {};
        const bool whole = info.value("WholeDisk", info.value("Whole")).toBool()
            || list.value("WholeDisks").toList().contains(id);
        if (info.value("DeviceIdentifier") != id || info.value("Internal", true).toBool()
            || !whole || info.value("VirtualOrPhysical") != "Physical")
            continue;
        Disk disk{id, info.value("MediaName").toString(), info.value("TotalSize", info.value("Size")).toLongLong(), {}};
        disk.uniqueId = identityOf(id);
        if (disk.size <= 0)
            continue;
        for (const auto &part : record.value("Partitions").toList()) {
            const auto folder = part.toMap().value("MountPoint").toString();
            if (folder.startsWith("/Volumes/"))
                disk.volumes << folder;
        }
        disks << disk;
    }
    return disks;
}

QList<Disk> externalDisks(QString &error, const Command &run) {
    return inventory(error, run, {}, registryIdentity);
}

QString eject(const Disk &disk, const Command &run) {
    QString error;
    const auto disks = externalDisks(error, run);
    for (const auto &current : disks) {
        if (current.id == disk.id && current.size == disk.size && current.name == disk.name)
            return run(diskutil, {"eject", disk.id}).error;
    }
    return error.isEmpty() ? QStringLiteral("O disco mudou. Atualize a lista.") : error;
}

QString mountImage(const QString &path, QStringList &folders, const Command &run) {
    folders.clear();
    QString error;
    const auto image = dictionary(run("/usr/bin/hdiutil", {"attach", "-readonly", "-nobrowse",
                                  "-plist", QFileInfo(path).absoluteFilePath()}), error);
    if (!error.isEmpty())
        return error;
    for (const auto &entity : image.value("system-entities").toList()) {
        const auto folder = entity.toMap().value("mount-point").toString();
        if (folder.startsWith("/Volumes/"))
            folders << folder;
    }
    return folders.isEmpty() ? QStringLiteral("Imagem anexada sem volume acessível no Finder.") : QString();
}


QString unmountImage(const QString &path, const Command &run) {
    QString error;
    const auto info = dictionary(run("/usr/bin/hdiutil", {"info", "-plist"}), error);
    if (!error.isEmpty())
        return error;
    const auto target = QFileInfo(path).canonicalFilePath();
    for (const auto &value : info.value("images").toList()) {
        const auto image = value.toMap();
        if (target.isEmpty() || QFileInfo(image.value("image-path").toString()).canonicalFilePath() != target)
            continue;
        for (const auto &entry : image.value("system-entities").toList()) {
            const auto device = entry.toMap().value("dev-entry").toString();
            if (QRegularExpression("^/dev/disk[0-9]+$").match(device).hasMatch())
                return run("/usr/bin/hdiutil", {"detach", device}).error;
        }
    }
    return "A imagem não está montada.";
}
QString nativePath(const Disk &disk) {
    return "/dev/" + disk.id;
}

// Runs diskutil with a hard ceiling so a wedged device can never freeze the
// elevated helper (which runs as root and cannot be killed by the app when the
// user cancels). On timeout the child is terminated and an error is returned,
// so the helper exits and the authorization session ends cleanly.
static QString runBoundedProgram(const QString &program, const QStringList &args, int timeoutMs) {
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, args);
    if (!process.waitForStarted(30000))
        return process.errorString().isEmpty() ? QStringLiteral("diskutil não respondeu.")
                                                : process.errorString();
    if (!process.waitForFinished(timeoutMs)) {
        process.terminate();
        if (!process.waitForFinished(3000))
            process.kill();
        process.waitForFinished(3000);
        return QStringLiteral(
            "Tempo esgotado em %1. Confira o estado do disco no Utilitário de Disco "
            "antes de tentar novamente.").arg(args.value(0));
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        QString error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (error.isEmpty())
            error = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
        return error.isEmpty() ? QStringLiteral("Operação recusada pelo sistema.") : error;
    }
    return {};
}

static QString runBounded(const QStringList &args, int timeoutMs) {
    return runBoundedProgram(diskutil, args, timeoutMs);
}

QString prepareDisk(const Disk &disk) {
    // A busy volume can wedge unmount; bound it so write/clone cannot hang here.
    return runBounded({"unmountDisk", disk.id}, 2 * 60 * 1000);
}

QStringList macEraseArguments(const Job &job) {
    const QString label = job.file.isEmpty() ? "GCPUSB" : job.file.toUpper();
    const QString scheme = job.options.isEmpty() ? "GPT" : job.options;
    if (!QStringList{"GPT", "MBR"}.contains(scheme)
        || !QStringList{"FAT32", "exFAT"}.contains(job.format)
        || !QRegularExpression("^[A-Z0-9][A-Z0-9 _-]{0,10}$").match(label).hasMatch()
        || job.disk.id.isEmpty() || parentDisk(job.disk.id) != job.disk.id)
        return {};
    return {"eraseDisk", job.format == "FAT32" ? "MS-DOS FAT32" : "ExFAT",
            label, scheme, "/dev/" + job.disk.id};
}

// Keep Disk Arbitration in the logged-in user's session. diskutil eraseDisk
// unmounts the target itself. Never replay an erase after a timeout or error.
QString formatSelectedMac(const Job &job, const std::atomic_bool &cancelled,
                          const Command &run, const std::function<QString(const QString &)> &identityOf) {
    const auto args = macEraseArguments(job);
    if (job.action != "format" || args.isEmpty())
        return "Confira o formato e o nome do volume (até 11 letras sem acentos, números, espaço, - ou _).";
    QString error;
    const auto disks = inventory(error, run, job.disk.id, identityOf);
    if (!error.isEmpty())
        return "Verificação antes de formatar: " + error;
    error = validate(job, disks);
    if (!error.isEmpty())
        return error;
    if (cancelled.load())
        return "cancelled";
    if (identityOf(job.disk.id) != job.disk.uniqueId)
        return "O disco mudou. Atualize a lista.";
    error = run(diskutil, args).error;
    return error.isEmpty() ? QString() : "Formatação de " + job.disk.id + ": " + error;
}

QString formatInUserSession(const Job &job, const std::atomic_bool &cancelled) {
    return formatSelectedMac(job, cancelled, [](const QString &program, const QStringList &args) -> Result {
        if (args.first() == "eraseDisk")
            return {{}, runBounded(args, 5 * 60 * 1000)};
        return execute(program, args);
    }, registryIdentity);
}

QString formatMac(const Job &job) {
    const auto args = macEraseArguments(job);
    if (args.isEmpty())
        return "Confira o formato e o nome do volume (até 11 letras sem acentos, números, espaço, - ou _).";
    return runBounded(args, 5 * 60 * 1000);
}

QString formatExternal(const Disk &disk, const QString &format) {
    return formatMac(Job{"format", disk, {}, {}, format});
}

QString mountEfi(const Disk &disk) {
    return changeMacEfi(disk, {}, true);
}

QString changeMacEfi(const Disk &disk, const QString &path, bool mount, const Command &run) {
    QString error;
    const auto data = dictionary(run(diskutil, {"list", "-plist", disk.id}), error);
    if (!error.isEmpty())
        return error;
    for (const auto &item : data.value("AllDisksAndPartitions").toList()) {
        for (const auto &value : item.toMap().value("Partitions").toList()) {
            const auto part = value.toMap();
            const auto id = part.value("DeviceIdentifier").toString();
            if (part.value("Content") == "EFI" && parentDisk(id) == disk.id && !disk.id.isEmpty()
                && id != disk.id && (path == "/dev/" + id || (mount && path.isEmpty()))) {
                return run(diskutil, {mount ? "mount" : "unmount", id}).error;
            }
        }
    }
    return "O disco selecionado não contém uma partição EFI.";
}

// The physical whole-disk identifier of the internal startup disk (e.g.
// "disk0"). The boot volume is a synthesized APFS device, so its number is not
// the physical disk; resolve it through the container's physical store, exactly
// as externalDisks() does when it protects the boot disk.
static QString bootDiskId(const Command &run = execute) {
    QString error;
    const auto root = dictionary(run(diskutil, {"info", "-plist", "/"}), error);
    if (!error.isEmpty())
        return {};
    auto stores = root.value("APFSPhysicalStores").toList();
    if (stores.isEmpty() && root.contains("APFSContainerReference")) {
        const auto containers = dictionary(run(diskutil, {"apfs", "list", "-plist"}), error);
        for (const auto &item : containers.value("Containers").toList()) {
            const auto container = item.toMap();
            if (container.value("ContainerReference") == root.value("APFSContainerReference"))
                stores = container.value("PhysicalStores").toList();
        }
    }
    if (!stores.isEmpty()) {
        const auto fields = stores.first().toMap();
        const QString store = fields.value("APFSPhysicalStore",
                                           fields.value("DeviceIdentifier")).toString();
        if (!store.isEmpty())
            return parentDisk(store);
    }
    if (root.contains("APFSContainerReference") || root.value("FilesystemType").toString().toLower() == "apfs")
        return {};
    // A non-APFS startup volume (rare today): its own parent disk holds the EFI.
    return parentDisk(root.value("DeviceIdentifier").toString());
}

// Never start a second copy of the GUI as root to enumerate disks.
// Only a validated disk slice and one of two fixed verbs reach osascript.
QString efiInUserSession(const Job &job, const std::atomic_bool &cancelled, const Command &query) {
    const bool system = job.action == "efi-system";
    if ((!system && job.action != "efi" && job.action != "efi-unmount")
        || !QRegularExpression("^/dev/disk[0-9]+s[0-9]+$").match(job.file).hasMatch())
        return "Partição EFI inválida.";
    Disk disk = job.disk;
    if (system) {
        disk.id = bootDiskId(query);
        if (disk.id.isEmpty())
            return "Não foi possível identificar o disco do sistema.";
    } else {
        QString error;
        const auto disks = inventory(error, query, disk.id, registryIdentity);
        if (!error.isEmpty())
            return error;
        error = validate(job, disks);
        if (!error.isEmpty())
            return error;
    }
    return changeMacEfi(disk, job.file, job.action != "efi-unmount",
        [&](const QString &program, const QStringList &args) -> Result {
            if (args.first() == "list")
                return query(program, args);
            if (cancelled.load())
                return {{}, "cancelled"};
            if (!system && registryIdentity(disk.id) != disk.uniqueId)
                return {{}, "O disco mudou. Atualize a lista."};
            const auto script = QString("do shell script \"/usr/sbin/diskutil %1 /dev/%2\" with administrator privileges")
                                    .arg(args.first(), args.last());
            return query("/usr/bin/osascript", {"-e", script});
        });
}

QString mountedMacEfi(const QString &path, QString &mount) {
    for (int attempt = 0; attempt < 5; ++attempt) {
        QString error;
        const auto info = dictionary(execute(diskutil, {"info", "-plist", path}), error);
        if (!error.isEmpty())
            return error;
        if ("/dev/" + info.value("DeviceIdentifier").toString() != path)
            return "O identificador da EFI mudou.";
        mount = info.value("MountPoint").toString();
        if (mount.startsWith("/Volumes/") && QDir(mount).exists())
            return {};
        QThread::msleep(250);
    }
    return "O sistema não informou onde a EFI foi montada. Atualize a lista.";
}

QString mountSystemEfi() { return mountSystemEfi({}); }

QString mountSystemEfi(const QString &path) {
    const QString boot = bootDiskId();
    if (boot.isEmpty())
        return "Não foi possível identificar o disco do sistema.";
    return changeMacEfi(Disk{boot, {}, 0, {}}, path, true);
}

QVariantList efiPartitionsOf(const Disk &disk);  // defined below

QVariantList systemEfiPartitions() {
    const QString boot = bootDiskId();
    if (boot.isEmpty())
        return {};
    QString error;
    const auto info = dictionary(execute(diskutil, {"info", "-plist", boot}), error);
    const QString name = info.value("MediaName").toString();
    QVariantList found = efiPartitionsOf(Disk{boot, name, 0, {}});
    for (QVariant &value : found) {
        auto part = value.toMap();
        part.insert("system", true);
        part.insert("drive", "/dev/" + boot);
        part.insert("model", name.isEmpty() ? boot : name);
        value = part;
    }
    return found;
}

QString hardwareReport() {
    const auto result = execute("/usr/sbin/system_profiler",
        {"SPHardwareDataType", "SPDisplaysDataType", "SPStorageDataType",
         "SPUSBDataType", "SPAudioDataType", "-detailLevel", "mini"});
    return result.error.isEmpty() ? QString::fromUtf8(result.output) : result.error;
}

// The EFI system partitions on one external disk, for the EFI & Kexts page.
QVariantList efiPartitionsOf(const Disk &disk) {
    QVariantList found;
    QString error;
    const auto data = dictionary(execute(diskutil, {"list", "-plist", disk.id}), error);
    if (!error.isEmpty())
        return found;
    for (const auto &item : data.value("AllDisksAndPartitions").toList()) {
        for (const auto &value : item.toMap().value("Partitions").toList()) {
            const auto part = value.toMap();
            const QString id = part.value("DeviceIdentifier").toString();
            if (part.value("Content") != "EFI" || parentDisk(id) != disk.id || id == disk.id)
                continue;
            QString e;
            const auto info = dictionary(execute(diskutil, {"info", "-plist", id}), e);
            found << QVariantMap{{"path", "/dev/" + id}, {"name", id}, {"label", "EFI"},
                                 {"fstype", "EFI"}, {"efi", true},
                                 {"size", info.value("TotalSize", info.value("Size")).toLongLong()},
                                 {"mountpoint", info.value("MountPoint").toString()}};
        }
    }
    return found;
}

// Disk images attached now (hdiutil), shaped for the Images page.
QVariantList attachedImages() {
    QVariantList images;
    QString error;
    const auto info = dictionary(execute("/usr/bin/hdiutil", {"info", "-plist"}), error);
    if (!error.isEmpty())
        return images;
    for (const auto &value : info.value("images").toList()) {
        const auto image = value.toMap();
        const QString path = image.value("image-path").toString();
        if (path.isEmpty() || path.startsWith("ram://"))
            continue;
        QStringList mounts;
        for (const auto &entry : image.value("system-entities").toList()) {
            const auto folder = entry.toMap().value("mount-point").toString();
            if (folder.startsWith("/Volumes/"))
                mounts << folder;
        }
        images << QVariantMap{{"loop", path}, {"image", path},
                              {"name", QFileInfo(path).fileName()}, {"mountpoints", mounts}};
    }
    return images;
}

// Repairs every file system on the external disk. EFI partitions are left alone.
QString repairDisk(const Disk &disk) {
    QString error;
    const auto data = dictionary(execute(diskutil, {"list", "-plist", disk.id}), error);
    if (!error.isEmpty())
        return error;
    QStringList targets;
    for (const auto &item : data.value("AllDisksAndPartitions").toList()) {
        for (const auto &value : item.toMap().value("Partitions").toList()) {
            const auto part = value.toMap();
            const QString id = part.value("DeviceIdentifier").toString();
            const QString content = part.value("Content").toString();
            if (id.isEmpty() || id == disk.id || content == "EFI")
                continue;
            targets << id;
        }
    }
    if (targets.isEmpty())
        targets << disk.id; // a whole-disk volume with no partition table
    QString firstError;
    for (const QString &id : targets) {
        const auto error = runBounded({"repairVolume", id}, 30 * 60 * 1000);
        if (!error.isEmpty() && firstError.isEmpty())
            firstError = error;
    }
    return firstError;
}

// Finds where diskutil mounted the main (non-EFI) volume of the disk.
static QString dataVolumeMount(const Disk &disk) {
    QString error;
    const auto data = dictionary(execute(diskutil, {"list", "-plist", disk.id}), error);
    if (!error.isEmpty())
        return {};
    for (const auto &item : data.value("AllDisksAndPartitions").toList()) {
        for (const auto &value : item.toMap().value("Partitions").toList()) {
            const auto part = value.toMap();
            const QString id = part.value("DeviceIdentifier").toString();
            if (parentDisk(id) != disk.id || id == disk.id || part.value("Content") == "EFI")
                continue;
            QString e;
            auto info = dictionary(execute(diskutil, {"info", "-plist", id}), e);
            QString mount = info.value("MountPoint").toString();
            if (mount.isEmpty()) {
                runLong(diskutil, {"mount", id});
                info = dictionary(execute(diskutil, {"info", "-plist", id}), e);
                mount = info.value("MountPoint").toString();
            }
            if (mount.startsWith("/Volumes/") && info.value("DeviceIdentifier") == id
                && QFileInfo(mount).canonicalFilePath() == mount)
                return mount;
        }
    }
    return {};
}

// Only invoke Apple's signed tool inside an installed full installer.
QString installMac(const Job &job) {
    const QString app = job.file;
    const QString tool = app + "/Contents/Resources/createinstallmedia";
    if (!QRegularExpression("^/Applications/Install macOS [^/]+[.]app$").match(app).hasMatch()
        || QFileInfo(tool).canonicalFilePath() != tool || !QFileInfo(tool).isExecutable())
        return "Instale o instalador completo da Apple em Aplicativos.";
    for (const QString &path : {app, tool}) {
        const auto check = runBoundedProgram("/usr/bin/codesign",
            {"--verify", "--strict", "-R=anchor apple", path}, 120000);
        if (!check.isEmpty())
            return "Assinatura Apple inválida. " + check;
    }
    QString error;
    const auto inventory = externalDisks(error);
    if (!error.isEmpty())
        return error;
    error = validate(job, inventory);
    if (!error.isEmpty())
        return error;
    error = runBounded({"eraseDisk", "JHFS+", "GCPINSTALL", "GPT", job.disk.id}, 300000);
    if (!error.isEmpty())
        return error;
    const auto volume = dataVolumeMount(job.disk);
    if (volume.isEmpty() || !QFileInfo(volume).fileName().startsWith("GCPINSTALL"))
        return "Volume de instalação indisponível.";
    return runBoundedProgram(tool, {"--volume", volume, "--nointeraction"}, 7200000);
}

// Erases the disk as FAT32/GPT and copies an OpenCore EFI folder onto it so the
// stick boots macOS. The whole disk is wiped first.
QString createOpenCoreUsb(const Disk &disk, const QString &efiFolder) {
    // Resolve the EFI source: accept either the EFI directory itself, or a
    // folder that contains one.
    QString source = efiFolder;
    if (QFileInfo(efiFolder).fileName().compare("EFI", Qt::CaseInsensitive) != 0
        && QDir(efiFolder).exists("EFI"))
        source = QDir(efiFolder).filePath("EFI");
    if (!QFileInfo(source).isDir())
        return "A pasta EFI do OpenCore não foi encontrada.";

    const QString error = formatExternal(disk, "FAT32");
    if (!error.isEmpty())
        return error;

    // diskutil mounts the fresh volume; give it a moment and locate it.
    QString mount;
    for (int attempt = 0; attempt < 10 && mount.isEmpty(); ++attempt) {
        mount = dataVolumeMount(disk);
        if (mount.isEmpty())
            QThread::msleep(300);
    }
    if (mount.isEmpty())
        return "O disco foi formatado, mas o volume não apareceu para copiar o EFI.";

    std::atomic_bool cancelled{false};
    const QString copyError = ImageTools::copyTree(source, mount + "/EFI", cancelled,
                                                   [](qint64, qint64) {});
    if (!copyError.isEmpty())
        return "O disco foi formatado, mas a cópia do EFI falhou: " + copyError;
    // macOS leaves AppleDouble "._" companions on FAT volumes; merge them away so
    // the OpenCore EFI is clean.
    execute("/usr/sbin/dot_clean", {"-m", mount});
    execute("/bin/sync", {});
    return {};
}

// Finds the wimlib splitter, needed only when install.wim is over 4 GB.
static QString wimlibPath() {
    for (const QString &dir : {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"})
        if (QFileInfo::exists(dir + QStringLiteral("/wimlib-imagex")))
            return dir + QStringLiteral("/wimlib-imagex");
    return QStandardPaths::findExecutable("wimlib-imagex");
}

QString createWindowsUsb(const Disk &disk, const QString &iso, const QString &optionsJson) {
    // Look inside the ISO before erasing anything.
    QStringList folders;
    QString error = mountImage(iso, folders, execute);
    if (!error.isEmpty())
        return error;
    const QString isoMount = folders.first();
    auto release = [&iso] { unmountImage(iso, execute); };

    QString sources;
    for (const QString &name : QDir(isoMount).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (name.compare("sources", Qt::CaseInsensitive) == 0)
            sources = isoMount + "/" + name;
    if (sources.isEmpty()) {
        release();
        return "Esta ISO não tem a pasta sources: não é o Windows Setup.";
    }
    const qint64 fat32Limit = 4LL * 1024 * 1024 * 1024 - 1;
    QString bigWim;
    for (const QFileInfo &file : QDir(sources).entryInfoList({"install.wim", "install.esd"}, QDir::Files))
        if (file.size() > fat32Limit)
            bigWim = file.filePath();
    const QString wimlib = bigWim.isEmpty() ? QString() : wimlibPath();
    if (!bigWim.isEmpty() && wimlib.isEmpty()) {
        release();
        return "Esta ISO tem uma imagem de instalação acima de 4 GB. Instale o wimlib "
               "(no Terminal: brew install wimlib) para dividi-la e caber em FAT32, e tente de novo.";
    }

    // eraseDisk unmounts and repartitions the stick as FAT32/GPT.
    error = formatExternal(disk, "FAT32");
    if (!error.isEmpty()) {
        release();
        return error;
    }
    QString usb;
    for (int attempt = 0; attempt < 10 && usb.isEmpty(); ++attempt) {
        usb = dataVolumeMount(disk);
        if (usb.isEmpty())
            QThread::msleep(300);
    }
    if (usb.isEmpty()) {
        release();
        return "O pendrive foi formatado, mas o volume não apareceu para copiar os arquivos.";
    }

    // Copy the ISO, leaving a big install.wim for the split below.
    std::atomic_bool cancelled{false};
    error = ImageTools::copyTree(isoMount, usb, cancelled, [](qint64, qint64) {},
                                 bigWim.isEmpty() ? 0 : fat32Limit);
    if (!error.isEmpty()) {
        release();
        return "A cópia dos arquivos do Windows falhou: " + error;
    }
    if (!bigWim.isEmpty()) {
        const QString out = usb + "/" + QFileInfo(sources).fileName() + "/install.swm";
        QDir().mkpath(QFileInfo(out).path());
        error = runBoundedProgram(wimlib, {"split", bigWim, out, "3800"}, 30 * 60 * 1000);
        if (!error.isEmpty()) {
            release();
            return "A divisão da imagem de instalação falhou: " + error;
        }
    }

    // Write the chosen Windows Setup answers (TPM bypass, local account, etc.).
    const Unattend::Options answers = windowsAnswers(optionsJson);
    if (answers.any()) {
        QFile xml(usb + "/autounattend.xml");
        const QByteArray data = Unattend::build(answers);
        if (!xml.open(QIODevice::WriteOnly) || xml.write(data) != data.size()) {
            release();
            return "Não foi possível gravar o autounattend.xml no pendrive.";
        }
        xml.close();
        if (!answers.wingetApps.isEmpty()) {
            const QString script = usb + "/" + QString::fromLatin1(Unattend::appsScriptOnStick);
            QDir().mkpath(QFileInfo(script).path());
            QFile file(script);
            const QByteArray contents = Unattend::appsScript(answers.wingetApps);
            if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()) {
                release();
                return "Não foi possível gravar o script de aplicativos no pendrive.";
            }
        }
    }
    execute("/usr/sbin/dot_clean", {"-m", usb});
    execute("/bin/sync", {});
    release();
    return {};
}
}
