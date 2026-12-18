#include "storage.h"
#include "plist.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

namespace MacStorage {
static const QString diskutil = QStringLiteral("/usr/sbin/diskutil");

Result execute(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    if (!process.waitForStarted())
        return {{}, process.errorString()};
    if (!process.waitForFinished(120000)) {
        process.kill();
        process.waitForFinished();
        return {{}, QStringLiteral("A operação excedeu o tempo limite.")};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString message = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return {{}, message.isEmpty() ? QStringLiteral("Falha ao executar %1").arg(program) : message};
    }
    return {process.readAllStandardOutput(), {}};
}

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
        if (info.value("DeviceIdentifier") != id || info.value("Internal", true).toBool()
            || !info.value("Whole").toBool() || info.value("VirtualOrPhysical") != "Physical")
            continue;
        Disk disk{id, info.value("MediaName").toString(), info.value("TotalSize").toLongLong(), {}};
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

QString sha256(const QString &path, QString &error) {
    error.clear();
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        error = file.errorString();
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}
}
