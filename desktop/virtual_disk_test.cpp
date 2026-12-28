#include "operations.h"
#include "plist.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QDebug>

using namespace DesktopStorage;

// Only the RAM disk or VHD created in this invocation may be touched.
static QString testDisk() {
    Disk disk{};
    disk.size = 128 * 1024 * 1024;
#ifdef Q_OS_MACOS
    const auto result = execute("/usr/bin/hdiutil", {"attach", "-nomount", "ram://262144"});
    if (!result.error.isEmpty())
        return result.error;
    const QString device = QString::fromUtf8(result.output).trimmed();
    if (!QRegularExpression("^/dev/disk[0-9]+$").match(device).hasMatch())
        return "Unexpected RAM disk identifier";
    const auto cleanup = qScopeGuard([&] { execute("/usr/bin/hdiutil", {"detach", device}); });
    const auto info = execute("/usr/sbin/diskutil", {"info", "-plist", device});
    QString parseError;
    const auto fields = Plist::parse(info.output, &parseError).toMap();
    if (!parseError.isEmpty() || !info.error.isEmpty())
        return info.error + parseError;
    const auto size = fields.value("TotalSize", fields.value("Size")).toLongLong();
    const auto type = fields.value("VirtualOrPhysical").toString();
    const auto bus = fields.value("BusProtocol").toString();
    const auto model = fields.value("MediaName").toString();
    const auto attached = execute("/usr/bin/hdiutil", {"info", "-plist"});
    bool ram = false;
    for (const auto &item : Plist::parse(attached.output).toMap().value("images").toList()) {
        const auto image = item.toMap();
        if (!image.value("image-path").toString().startsWith("ram://"))
            continue;
        for (const auto &entity : image.value("system-entities").toList())
            if (entity.toMap().value("dev-entry") == device)
                ram = true;
    }
    const bool virtualImage = type == "Virtual" || bus == "Disk Image";
    const auto inventory = execute("/usr/sbin/diskutil", {"list", "-plist", device});
    const auto wholeDisks = Plist::parse(inventory.output).toMap().value("WholeDisks").toList();
    const bool whole = wholeDisks.contains(device.mid(5))
        || fields.value("WholeDisk", fields.value("Whole")).toBool();
    if (!ram || !virtualImage || !whole || size != disk.size || fields.value("DeviceIdentifier") != device.mid(5))
        return QString("RAM disk identity failed. %1 %2 %3 size=%4 whole=%5 id=%6 ram=%7")
            .arg(type, bus, model).arg(size).arg(whole)
            .arg(fields.value("DeviceIdentifier").toString()).arg(ram);
    disk.id = device.mid(5);
    if (QCoreApplication::arguments().contains("--format-only")) {
        const auto error = formatMac(Job{"format", disk, {}, "BACKUP", "exFAT", "GPT"});
        if (!error.isEmpty())
            return error;
        const auto after = execute("/usr/sbin/diskutil", {"list", "-plist", device});
        const auto records = Plist::parse(after.output).toMap().value("AllDisksAndPartitions").toList();
        for (const auto &item : records) {
            const auto record = item.toMap();
            if (record.value("DeviceIdentifier") != disk.id || record.value("Content") != "GUID_partition_scheme")
                continue;
            for (const auto &partition : record.value("Partitions").toList()) {
                const auto id = partition.toMap().value("DeviceIdentifier").toString();
                if (!id.startsWith(disk.id + "s"))
                    continue;
                const auto detail = execute("/usr/sbin/diskutil", {"info", "-plist", id});
                const auto data = Plist::parse(detail.output).toMap();
                if (data.value("VolumeName") == "BACKUP" && data.value("FilesystemType").toString().toLower() == "exfat")
                    return {};
            }
        }
        return "Missing GPT/exFAT BACKUP volume on disposable RAM disk";
    }
#elif defined(Q_OS_WIN)
    QTemporaryDir temp;
    if (!temp.isValid())
        return temp.errorString();
    const QString file = QDir::toNativeSeparators(temp.filePath("disposable.vhd"));
    const QString ps = "C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe";
    const QString init = "$ErrorActionPreference='Stop'; $path=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('"
                         + QString::fromLatin1(file.toUtf8().toBase64()) + "')); ";
    QFile script(temp.filePath("create.txt"));
    if (!script.open(QIODevice::WriteOnly))
        return script.errorString();
    script.write(("create vdisk file=\"" + file + "\" maximum=128 type=expandable\r\nattach vdisk\r\n").toLocal8Bit());
    script.close();
    const auto created = execute("C:/Windows/System32/diskpart.exe", {"/s", script.fileName()});
    if (!created.error.isEmpty())
        return created.error;
    const auto cleanup = qScopeGuard([&] {
        execute(ps, {"-NoProfile", "-Command", init + "Dismount-DiskImage -ImagePath $path"});
    });
    const auto checked = execute(ps, {"-NoProfile", "-Command", init + R"(
        $disk = Get-DiskImage -ImagePath $path | Get-Disk
        if ($disk.IsSystem -or $disk.IsBoot -or $disk.Size -ne 128MB -or
            $disk.BusType -ne 'File Backed Virtual') { throw 'Invalid VHD' }
        $disk.Number
    )"});
    disk.id = QString::fromLatin1(checked.output).trimmed();
    if (!checked.error.isEmpty())
        return checked.error;
    if (!QRegularExpression("^[0-9]+$").match(disk.id).hasMatch())
        return "Could not confirm test disk identity";
#else
    return "Native system required";
#endif
    QFile deviceFile;
    if (!openDevice(deviceFile, disk, true))
        return "Cannot open test disk: " + deviceFile.errorString();
    QBuffer testImage;
    testImage.setData(QByteArray(1024 * 1024, 't'));
    if (!testImage.open(QIODevice::ReadOnly))
        return "Cannot open test image";
    const auto error = copyVerified(testImage, deviceFile, testImage.size());
    if (!error.isEmpty())
        return error;
    deviceFile.close();
#ifdef Q_OS_WIN
    // The production formatter deliberately refuses virtual disks.
    if (formatExternal(disk, "exFAT").isEmpty())
        return "USB-only restriction failed";
    return {};
#else
    return formatExternal(disk, "exFAT");
#endif
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto error = testDisk();
    if (!error.isEmpty()) {
        qCritical().noquote() << error;
        return 1;
    }
    return 0;
}
