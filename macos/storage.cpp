#include "operations.h"
#ifdef Q_OS_MACOS
#include <IOKit/IOKitLib.h>
#include <IOKit/IOBSD.h>
#endif
#include "plist.h"
#include "imagetools.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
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

QList<Disk> externalDisks(QString &error, const Command &run) {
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
        if (id.isEmpty() || parentDisk(id) != id || protectedDisks.contains(id))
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
#ifdef Q_OS_MACOS
        // The registry entry changes when a device is unplugged and its BSD name reused.
        auto media = IOServiceGetMatchingService(kIOMainPortDefault,
            IOBSDNameMatching(kIOMainPortDefault, 0, id.toUtf8().constData()));
        if (media) {
            uint64_t identity = 0;
            if (IORegistryEntryGetRegistryEntryID(media, &identity) == KERN_SUCCESS)
                disk.uniqueId = QString::number(identity);
            IOObjectRelease(media);
        }
#endif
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

QString prepareDisk(const Disk &disk) {
    return runLong(diskutil, {"unmountDisk", disk.id}).error;
}

QString formatExternal(const Disk &disk, const QString &format) {
    const auto type = format == "FAT32" ? "MS-DOS FAT32" : "ExFAT";
    return runLong(diskutil, {"eraseDisk", type, "GCPUSB", "GPT", disk.id}).error;
}

QString mountEfi(const Disk &disk) {
    QString error;
    const auto data = dictionary(execute(diskutil, {"list", "-plist", disk.id}), error);
    if (!error.isEmpty())
        return error;
    for (const auto &item : data.value("AllDisksAndPartitions").toList()) {
        for (const auto &value : item.toMap().value("Partitions").toList()) {
            const auto part = value.toMap();
            const auto id = part.value("DeviceIdentifier").toString();
            if (part.value("Content") == "EFI" && parentDisk(id) == disk.id && id != disk.id)
                return runLong(diskutil, {"mount", id}).error;
        }
    }
    return "O disco selecionado não contém uma partição EFI.";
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
        const auto result = runLong(diskutil, {"repairVolume", id});
        if (!result.error.isEmpty() && firstError.isEmpty())
            firstError = result.error;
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
            if (id.isEmpty() || id == disk.id || part.value("Content") == "EFI")
                continue;
            QString e;
            auto info = dictionary(execute(diskutil, {"info", "-plist", id}), e);
            QString mount = info.value("MountPoint").toString();
            if (mount.isEmpty()) {
                runLong(diskutil, {"mount", id});
                info = dictionary(execute(diskutil, {"info", "-plist", id}), e);
                mount = info.value("MountPoint").toString();
            }
            if (!mount.isEmpty())
                return mount;
        }
    }
    return {};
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
}
