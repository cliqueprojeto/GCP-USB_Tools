#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Changes to an OpenCore EFI folder (the folder named EFI, holding OC/).
// Every change to config.plist first keeps a dated copy beside it, and is
// written atomically, so a failed write never leaves a half file behind.
namespace OpenCore {

// Accepts the EFI folder itself, a partition's root, or OC/ and returns the
// EFI folder, or an empty string when there is no OC/config.plist below it.
QString resolveEfi(const QString &path);

QVariantMap readConfig(const QString &efi, QString *error);
bool writeConfig(const QString &efi, const QVariantMap &config, QString *error);

// Kernel > Add, in load order: bundle, enabled, present (on disk), plugin
// (a bundle inside another kext), comment, minKernel, maxKernel.
QVariantList kexts(const QString &efi, QString *error);

// Copies the kext into OC/Kexts (replacing an older copy) and lists it, with
// its plug-ins, right after the last kext it depends on, so it loads after
// Lilu or VirtualSMC as it must. A kext already listed is enabled again.
bool addKext(const QString &efi, const QString &kextPath, QString *error);
bool setKextEnabled(const QString &efi, int index, bool enabled, QString *error);
bool moveKext(const QString &efi, int index, int delta, QString *error);
// Unlists the kext and its plug-ins; the folder moves to OC/Kexts-removed.
bool removeKext(const QString &efi, int index, QString *error);

QString bootArgs(const QString &efi);
bool setBootArgs(const QString &efi, const QString &args, QString *error);
QString productName(const QString &efi);

// Dated copies of config.plist, newest first, and putting one back.
QStringList backups(const QString &efi);
bool restoreBackup(const QString &efi, const QString &name, QString *error);

// What would stop the EFI from booting: listed kexts missing from disk, kexts
// on disk that aren't listed, a plug-in loading before its parent, missing
// drivers or SSDTs. Each problem is a map with a kind ("missing-kext",
// "unlisted-kext", "plugin-order", "missing-driver", "missing-acpi",
// "no-config") and the item it is about, so the window words it.
QVariantList diagnose(const QString &efi);
}
