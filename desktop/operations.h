#pragma once
#include "storage.h"
#include <QIODevice>
#include <QFile>
#include <QVariantList>
#include <atomic>
#include <functional>

namespace DesktopStorage {
struct Job {
    QString action;
    Disk disk;
    Disk source;
    QString file;
    QString format;
};
QString validate(const Job &job, const QList<Disk> &inventory);
QString runAuthorized(const Job &job);
// Same as runAuthorized, but cancellable and reporting progress. The current
// privileged step does not stream byte counts, so progress stays indeterminate
// until the elevated helper gains a progress channel; cancellation is honoured
// before the helper is launched.
QString runAuthorizedJob(const Job &job, const std::atomic_bool &cancelled,
                         const std::function<void(qint64, qint64)> &progress);
// Disk images attached on this computer now, shaped for the Images page:
// [{loop(=image path), image, name, mountpoints:[...]}]. Platform-specific.
QVariantList attachedImages();
int helper(const QString &encoded);
QString copyVerified(QIODevice &input, QIODevice &output, qint64 bytes,
                     QIODevice *badRanges = nullptr);
QString hardwareReport();
QString formatExternal(const Disk &disk, const QString &format);
QString mountEfi(const Disk &disk);
// Mounts the EFI partition of the internal startup disk. Mount-only and fully
// reversible, so it is the single privileged action allowed to touch the boot
// disk; it never erases or writes partitions. Platform-specific.
QString mountSystemEfi();
// The startup disk's EFI partition(s), shaped like efiPartitionsOf() but with
// system=true. Reading the partition map needs no privileges. Platform-specific.
QVariantList systemEfiPartitions();
// Checks and repairs the file systems on an external disk (platform-specific).
QString repairDisk(const Disk &disk);
// Erases the disk (FAT32/GPT) and lays an OpenCore EFI folder onto it, making a
// bootable macOS/Hackintosh stick. `efiFolder` is the EFI directory (or a folder
// that contains one). Platform-specific.
QString createOpenCoreUsb(const Disk &disk, const QString &efiFolder);
QString prepareDisk(const Disk &disk);
bool openDevice(QFile &file, const Disk &disk, bool writable);
QString nativePath(const Disk &disk);
Result runLong(const QString &program, const QStringList &args);
}
