#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>

// Builds a ready-to-boot OpenCore EFI folder from a Hackintosh diagnosis
// (hackmatch's report). It downloads OpenCore and every kext the report
// asks for, from their official GitHub releases, writes config.plist with
// the quirks, patches, SMBIOS and boot arguments for the machine, and lays
// out the EFI folder. Kexts the report marks "manual" (NootedRed, whose
// licence forbids redistribution) are never fetched: they are listed back
// for the user to add by hand on the EFI & Kexts page.
namespace EfiBuild {

// How the build reports back as it runs. stage is a short translated line,
// percent is 0..100 (or -1 when unknown), detail names the current item.
using Progress = std::function<void(const QString &stage, int percent, const QString &detail)>;

struct Outcome {
    bool ok = false;
    QString error;        // set when ok is false
    QString efiPath;      // the EFI folder that was written
    QString ocVersion;    // the OpenCore release used
    QStringList manual;   // kexts the user must add by hand (names)
    QStringList notes;    // anything worth telling the user
};

// Pure assembly of config.plist from the OpenCore Sample.plist and the
// pieces resolved from the report and the database. No disk, no network,
// so the tests can pin it down.
//   quirks  : the database's quirks map (has _base and the platforms)
//   platform: the quirks/ACPI key, e.g. "amd-zen-laptop" or "coffee-lake"
//   kextAdd : Kernel > Add entries, already in load order
//   acpiFiles, drivers: file names placed in OC/ACPI and OC/Drivers
//   amdPatches: Kernel > Patch entries (empty for Intel)
QVariantMap assembleConfig(const QVariantMap &sample, const QVariantMap &quirks,
                           const QString &platform, const QString &bootArgs,
                           const QString &smbios, const QVariantList &kextAdd,
                           const QStringList &acpiFiles, const QStringList &drivers,
                           const QVariantList &amdPatches, const QString &serial,
                           const QString &mlb, const QString &uuid, const QByteArray &rom);

// Edits the AMD_Vanilla Kernel > Patch array so the "cpuid_cores_per_package"
// patches force the machine's real physical core count. Returns the array
// ready to drop into config.plist.
QVariantList amdCorePatches(const QVariantList &patches, int physicalCores);

// The whole job: download, assemble, write. Runs on a worker thread.
Outcome build(const QVariantMap &report, const QVariantMap &db, const QString &destDir,
              const Progress &progress, const std::atomic_bool &cancelled);

} // namespace EfiBuild
