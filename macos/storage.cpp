#include "operations.h"
#ifdef Q_OS_MACOS
#include <IOKit/IOKitLib.h>
#include <IOKit/IOBSD.h>
#endif
#include "plist.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QVariantList>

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
}
