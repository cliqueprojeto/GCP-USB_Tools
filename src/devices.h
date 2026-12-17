#pragma once

#include <QByteArray>
#include <QString>
#include <QVariantList>

// What `lsblk --json` reports, turned into what the window shows. A drive that
// holds the running system (/, /boot, /home, swap, even inside LUKS or LVM) is
// marked `system` and is never offered as a target.
namespace Devices {

// The columns parse() expects, in lsblk's -o syntax.
QString lsblkColumns();

// Each drive is a map: path, name, model, size (bytes), transport, removable,
// system, partitions (path, name, label, fstype, size, mountpoint, efi).
QVariantList parse(const QByteArray &lsblkJson);

// Every EFI system partition on every drive, the system's own included, each
// with the drive's model and path beside it.
QVariantList efiPartitions(const QVariantList &drives);

// The partition device for number n on a disk: sdb → sdb1, nvme0n1 → nvme0n1p1.
QString partitionPath(const QString &disk, int number);

// Whether a path names a whole disk that this app may ever write to.
bool isDiskPath(const QString &path);
}
