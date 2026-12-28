#pragma once
#include "storage.h"
#include "unattend.h"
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
    QString options;  // base64 JSON of the Windows Setup answers, for "windows-usb"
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
Result runLong(const QString &program, const QStringList &args);
QString formatWindows(const Job &job, const Command &run = runLong);
QString changeWindowsEfi(const Job &job, const Command &run = runLong);
QStringList macEraseArguments(const Job &job);
QString formatMac(const Job &job);
QString mountedMacEfi(const QString &path, QString &mount);
QString efiInUserSession(const Job &job, const std::atomic_bool &cancelled, const Command &query);
QString formatInUserSession(const Job &job, const std::atomic_bool &cancelled);
QString formatSelectedMac(const Job &job, const std::atomic_bool &cancelled,
                          const Command &run, const std::function<QString(const QString &)> &identityOf);
QString installMac(const Job &job);
QString changeMacEfi(const Disk &disk, const QString &path, bool mount, const Command &run = execute);
QString mountEfi(const Disk &disk);
// Mounts the EFI partition of the internal startup disk. Mount-only and fully
// reversible, so it is the single privileged action allowed to touch the boot
// disk; it never erases or writes partitions. Platform-specific.
QString mountSystemEfi();
QString mountSystemEfi(const QString &path);
// The startup disk's EFI partition(s), shaped like efiPartitionsOf() but with
// system=true. Reading the partition map needs no privileges. Platform-specific.
QVariantList systemEfiPartitions();
// Checks and repairs the file systems on an external disk (platform-specific).
QString repairDisk(const Disk &disk);
// Erases the disk (FAT32/GPT) and lays an OpenCore EFI folder onto it, making a
// bootable macOS/Hackintosh stick. `efiFolder` is the EFI directory (or a folder
// that contains one). Platform-specific.
QString createOpenCoreUsb(const Disk &disk, const QString &efiFolder);
// Builds a bootable Windows Setup stick (Rufus-style): formats the disk FAT32,
// copies the ISO's files, splits an install.wim over 4 GB so it fits FAT32, and
// writes the chosen autounattend.xml (TPM/Secure Boot bypass, local account,
// privacy answers, app list). `optionsJson` is the base64 JSON of those
// answers. Platform-specific.
QString createWindowsUsb(const Disk &disk, const QString &iso, const QString &optionsJson);
// Turns the base64 JSON the Write page sends (bypass/online/privacy/regional/
// bitlocker/user/apps) into the Windows Setup answers for autounattend.xml.
Unattend::Options windowsAnswers(const QString &optionsJson);
QString prepareDisk(const Disk &disk);
bool openDevice(QFile &file, const Disk &disk, bool writable);
QString nativePath(const Disk &disk);

}
