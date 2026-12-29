#include "osdetect.h"
#include <QDir>
#include "imageinfo.h"

#include <QFile>
#include <QFileInfo>

namespace {

QString compressionOf(const QByteArray &head) {
    if (head.startsWith("\xFD" "7zXZ"))
        return "xz";
    if (head.startsWith("\x1F\x8B"))
        return "gz";
    if (head.startsWith("\x28\xB5\x2F\xFD"))
        return "zst";
    if (head.startsWith("BZh"))
        return "bz2";
    return {};
}

// Windows Setup ISOs are labelled by Microsoft's build system this way, and
// their ISO 9660 side holds little more than a README, so the label is the
// dependable sign. CCCOMA is the consumer media, CPBA/CCSA/CENA volume media.
bool looksLikeWindows(const QString &label) {
    static const QStringList prefixes{"CCCOMA_", "CPBA_", "CCSA_", "CENA_", "J_CCSA", "CPRA_", "SSS_X64", "GSP1RM", "ESD-ISO", "WIN"};
    for (const QString &prefix : prefixes)
        if (label.startsWith(prefix, Qt::CaseInsensitive))
            return true;
    return false;
}

} // namespace

QVariantMap ImageInfo::inspect(const QString &path) {
    const QFileInfo info(path);
    QVariantMap result{
        {"path", info.absoluteFilePath()},
        {"name", info.fileName()},
        {"size", info.size()},
        {"kind", "unknown"},
        {"compression", ""},
        {"hybrid", false},
        {"volumeLabel", ""},
        {"windows", false},
    };
    QFile file(path);
    if (!info.isFile() || !file.open(QIODevice::ReadOnly))
        return result;

    const QByteArray head = file.read(0x9000);
    const QString compression = compressionOf(head);
    result.insert("compression", compression);
    if (!compression.isEmpty()) {
        // What's inside is almost always a raw disk image (.img.xz, .raw.gz).
        result.insert("kind", "img");
        return result;
    }

    const bool hasMbr = head.size() >= 512 && quint8(head[510]) == 0x55 && quint8(head[511]) == 0xAA;
    const bool iso = head.size() >= 0x8006 && head.mid(0x8001, 5) == "CD001";
    if (iso) {
        const QString label = QString::fromLatin1(head.mid(0x8028, 32)).remove(QChar(0)).trimmed();
        result.insert("kind", "iso");
        result.insert("volumeLabel", label);
        result.insert("hybrid", hasMbr);
        result.insert("windows", !hasMbr && looksLikeWindows(label));
        return result;
    }
    // A UDF-only ISO (no CD001) has its descriptor at 32 KiB too.
    if (head.size() >= 0x8006 && (head.mid(0x8001, 5) == "BEA01" || head.mid(0x8001, 5) == "NSR02")) {
        result.insert("kind", "iso");
        result.insert("windows", true);
        return result;
    }
    // Apple disk images end in a "koly" trailer and can't be written raw.
    if (info.suffix().compare("dmg", Qt::CaseInsensitive) == 0) {
        result.insert("kind", "dmg");
        return result;
    }
    result.insert("kind", "img");
    result.insert("hybrid", hasMbr);
    return result;
}

QStringList ImageInfo::decompressor(const QString &compression, const QString &path) {
    if (compression == "xz")
        return {"xz", "-dc", "--", path};
    if (compression == "gz")
        return {"gzip", "-dc", "--", path};
    if (compression == "zst")
        return {"zstd", "-dc", "--", path};
    if (compression == "bz2")
        return {"bzip2", "-dc", "--", path};
    return {};
}

QVariantList ImageInfo::localInstallers(const QString &family, const QString &folder) {
    QVariantList result;
    const bool apple = family == "macOS";
    const auto base = apple ? QString("/Applications") : folder;
    if (base.isEmpty())
        return {};
    const QDir dir(base);
    const QStringList patterns = apple ? QStringList{"Install macOS *.app"} : QStringList{"*.iso", "*.img", "*.raw"};
    for (const auto &file : dir.entryInfoList(patterns, apple ? QDir::Dirs : QDir::Files, QDir::Name)) {
        const auto path = file.absoluteFilePath();
        if (apple) {
            if (!QFileInfo(path + "/Contents/Resources/createinstallmedia").isExecutable())
                continue;
        } else {
            const auto image = ImageInfo::inspect(path);
            const bool windows = image.value("windows").toBool()
                || OsDetect::fromNames(image.value("volumeLabel").toString(), file.fileName()).value("os") == "windows";
            if (windows != (family == "Windows") || (!windows && !image.value("hybrid").toBool()))
                continue;
        }
        result << QVariantMap{{"name", file.fileName()}, {"path", path}};
    }
    return result;
}
