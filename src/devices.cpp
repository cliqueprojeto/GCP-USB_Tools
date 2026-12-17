#include "devices.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace {

const QString efiType = QStringLiteral("c12a7328-f81f-11d2-ba4b-00a0c93ec93b");

const QSet<QString> &systemMounts() {
    static const QSet<QString> mounts{"/", "/boot", "/boot/efi", "/efi", "/home", "/usr", "/var", "[SWAP]"};
    return mounts;
}

QStringList mountpoints(const QJsonObject &node) {
    QStringList found;
    for (const QJsonValue &value : node.value("mountpoints").toArray())
        if (value.isString() && !value.toString().isEmpty())
            found << value.toString();
    if (found.isEmpty() && node.value("mountpoint").isString())
        found << node.value("mountpoint").toString();
    return found;
}

// lsblk writes booleans as true/false in newer versions and "1"/"0" in older.
bool flag(const QJsonValue &value) {
    if (value.isBool())
        return value.toBool();
    if (value.isString())
        return value.toString() == "1" || value.toString() == "true";
    return value.toInt() != 0;
}

qint64 number(const QJsonValue &value) {
    return value.isString() ? value.toString().toLongLong() : static_cast<qint64>(value.toDouble());
}

// Whether this node or anything stacked on it (a LUKS mapping, an LVM volume)
// is mounted where the running system lives.
bool holdsSystem(const QJsonObject &node) {
    for (const QString &mount : mountpoints(node))
        if (systemMounts().contains(mount))
            return true;
    for (const QJsonValue &child : node.value("children").toArray())
        if (holdsSystem(child.toObject()))
            return true;
    return false;
}

// The first mountpoint of a partition, or of what's stacked on it.
QString firstMount(const QJsonObject &node) {
    const QStringList mounts = mountpoints(node);
    if (!mounts.isEmpty())
        return mounts.first();
    for (const QJsonValue &child : node.value("children").toArray())
        if (const QString mount = firstMount(child.toObject()); !mount.isEmpty())
            return mount;
    return {};
}

} // namespace

QString Devices::lsblkColumns() {
    return QStringLiteral("NAME,PATH,SIZE,MODEL,VENDOR,TRAN,RM,HOTPLUG,TYPE,MOUNTPOINTS,LABEL,FSTYPE,PARTTYPE,PARTLABEL");
}

QVariantList Devices::parse(const QByteArray &lsblkJson) {
    QVariantList drives;
    const QJsonArray devices = QJsonDocument::fromJson(lsblkJson).object().value("blockdevices").toArray();
    for (const QJsonValue &value : devices) {
        const QJsonObject disk = value.toObject();
        if (disk.value("type").toString() != "disk")
            continue;
        const QString name = disk.value("name").toString();
        // zram, loop and ram devices are memory, not drives.
        if (name.startsWith("zram") || name.startsWith("loop") || name.startsWith("ram"))
            continue;
        const qint64 size = number(disk.value("size"));
        if (size <= 0)
            continue;
        const QString transport = disk.value("tran").toString();
        QVariantList partitions;
        for (const QJsonValue &child : disk.value("children").toArray()) {
            const QJsonObject part = child.toObject();
            if (part.value("type").toString() != "part")
                continue;
            const QString type = part.value("parttype").toString().toLower();
            partitions << QVariantMap{
                {"path", part.value("path").toString()},
                {"name", part.value("name").toString()},
                {"label", part.value("label").toString().isEmpty() ? part.value("partlabel").toString()
                                                                    : part.value("label").toString()},
                {"fstype", part.value("fstype").toString()},
                {"size", number(part.value("size"))},
                {"mountpoint", firstMount(part)},
                {"efi", type == efiType || (type == "0xef")},
            };
        }
        QString model = disk.value("model").toString().simplified();
        const QString vendor = disk.value("vendor").toString().simplified();
        if (model.isEmpty())
            model = vendor;
        drives << QVariantMap{
            {"path", disk.value("path").toString()},
            {"name", name},
            {"model", model.isEmpty() ? name : model},
            {"size", size},
            {"transport", transport},
            {"removable", flag(disk.value("rm")) || flag(disk.value("hotplug")) || transport == "usb" || transport == "mmc"},
            {"system", holdsSystem(disk)},
            {"partitions", partitions},
        };
    }
    return drives;
}

QVariantList Devices::efiPartitions(const QVariantList &drives) {
    QVariantList found;
    for (const QVariant &driveValue : drives) {
        const QVariantMap drive = driveValue.toMap();
        for (const QVariant &partValue : drive.value("partitions").toList()) {
            QVariantMap part = partValue.toMap();
            if (!part.value("efi").toBool())
                continue;
            part.insert("drive", drive.value("path"));
            part.insert("model", drive.value("model"));
            part.insert("system", drive.value("system"));
            found << part;
        }
    }
    return found;
}

QString Devices::partitionPath(const QString &disk, int number) {
    const bool needsP = !disk.isEmpty() && disk.back().isDigit();
    return disk + (needsP ? "p" : "") + QString::number(number);
}

bool Devices::isDiskPath(const QString &path) {
    static const QRegularExpression disk("^/dev/(sd[a-z]{1,2}|nvme[0-9]+n[0-9]+|mmcblk[0-9]+|vd[a-z]+)$");
    return disk.match(path).hasMatch();
}
