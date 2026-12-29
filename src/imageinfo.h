#pragma once

#include <QString>
#include <QVariantMap>

// What kind of image a file is, from its first bytes rather than its name.
namespace ImageInfo {

// path, name, size, kind ("iso", "img", "dmg", "unknown"), compression
// ("", "xz", "gz", "zst", "bz2"), hybrid (an ISO that also carries a
// partition table, so it boots when copied byte for byte), volumeLabel, and
// windows (an ISO that looks like Windows Setup, which must be unpacked to a
// FAT32 stick rather than copied).
QVariantList localInstallers(const QString &family, const QString &folder);
QVariantMap inspect(const QString &path);

// The tool and arguments that decompress to stdout, or an empty program.
QStringList decompressor(const QString &compression, const QString &path);
}
