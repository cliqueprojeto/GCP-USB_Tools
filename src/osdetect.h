#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

// Which operating system an image holds, from its volume label, its file
// name and, when it can be listed, the files inside. Used for the badge and
// name on the Write page, and to choose Windows options by architecture.
namespace OsDetect {

// os: an id for the badge ("windows", "ubuntu", "fedora", … "linux", "unknown"),
// osName: what to show ("Windows 11", "Ubuntu 24.04"), arch ("x64", "x86",
// "arm64" or ""), language (Windows media, e.g. "pt-BR").
QVariantMap fromNames(const QString &volumeLabel, const QString &fileName);

// Refines the guess with the ISO's file list (bsdtar -tf): EFI loaders tell
// the architecture, and folders like casper/ or LiveOS/ the family.
QVariantMap refine(const QVariantMap &guess, const QStringList &entries);
}
