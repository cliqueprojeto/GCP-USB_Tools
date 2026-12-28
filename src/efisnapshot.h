#pragma once

#include <QString>

namespace EfiSnapshot {
// On success, path identifies the backup or the preserved previous EFI.
struct Result {
    QString path;
    QString error;
};
Result save(const QString &efi, const QString &destination);
Result restore(const QString &backup, const QString &efi);
}
