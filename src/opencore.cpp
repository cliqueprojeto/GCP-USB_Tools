#include "opencore.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>

#include "plist.h"

namespace {

const QString nvramGuid = QStringLiteral("7C436110-AB2A-4BBB-A880-FE41995C9F82");
constexpr int keptBackups = 15;

QString configPath(const QString &efi) { return efi + "/OC/config.plist"; }
QString kextsDir(const QString &efi) { return efi + "/OC/Kexts"; }

QVariantMap readInfo(const QString &bundle) {
    QFile file(bundle + "/Contents/Info.plist");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return Plist::parse(file.readAll()).toMap();
}

bool copyTree(const QString &from, const QString &to, QString *error) {
    if (!QDir().mkpath(to)) {
        *error = QObject::tr("Could not create %1").arg(to);
        return false;
    }
    QDirIterator it(from, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString target = to + "/" + QDir(from).relativeFilePath(it.filePath());
        if (it.fileInfo().isDir()) {
            if (!QDir().mkpath(target)) {
                *error = QObject::tr("Could not create %1").arg(target);
                return false;
            }
        } else if (!QFile::copy(it.filePath(), target)) {
            *error = QObject::tr("Could not copy %1").arg(it.filePath());
            return false;
        }
    }
    return true;
}

QVariantList kernelAdd(const QVariantMap &config) {
    return config.value("Kernel").toMap().value("Add").toList();
}

void setKernelAdd(QVariantMap &config, const QVariantList &add) {
    QVariantMap kernel = config.value("Kernel").toMap();
    kernel.insert("Add", add);
    config.insert("Kernel", kernel);
}

QString bundleOf(const QVariant &entry) { return entry.toMap().value("BundlePath").toString(); }

// The top kext a bundle path belongs to: "VoodooI2C.kext/Contents/PlugIns/X.kext" → "VoodooI2C.kext".
QString topKext(const QString &bundle) { return bundle.section('/', 0, 0); }

QVariantMap entryFor(const QString &efi, const QString &bundle) {
    const QString full = kextsDir(efi) + "/" + bundle;
    const QString executable = readInfo(full).value("CFBundleExecutable").toString();
    const bool hasExecutable = !executable.isEmpty() && QFile::exists(full + "/Contents/MacOS/" + executable);
    return QVariantMap{
        {"Arch", "Any"},
        {"BundlePath", bundle},
        {"Comment", ""},
        {"Enabled", true},
        {"ExecutablePath", hasExecutable ? "Contents/MacOS/" + executable : ""},
        {"MaxKernel", ""},
        {"MinKernel", ""},
        {"PlistPath", "Contents/Info.plist"},
    };
}

// The kext's own bundle and every plug-in kext inside it that carries code or
// matching personalities, parents first, as OpenCore wants them listed.
QStringList bundlesIn(const QString &efi, const QString &kextName) {
    QStringList bundles{kextName};
    const QString plugins = kextsDir(efi) + "/" + kextName + "/Contents/PlugIns";
    for (const QFileInfo &plugin : QDir(plugins).entryInfoList({"*.kext"}, QDir::Dirs, QDir::Name))
        bundles << kextName + "/Contents/PlugIns/" + plugin.fileName();
    return bundles;
}

} // namespace

QString OpenCore::resolveEfi(const QString &path) {
    QString candidate = QDir::cleanPath(path);
    for (const QString &tryPath : {candidate, candidate + "/EFI", QFileInfo(candidate).path()}) {
        if (QFile::exists(configPath(tryPath)))
            return tryPath;
    }
    return {};
}

QVariantMap OpenCore::readConfig(const QString &efi, QString *error) {
    QFile file(configPath(efi));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QObject::tr("config.plist could not be opened");
        return {};
    }
    QString parseError;
    const QVariant root = Plist::parse(file.readAll(), &parseError);
    if (root.typeId() != QMetaType::QVariantMap) {
        *error = QObject::tr("config.plist is not valid: %1").arg(parseError);
        return {};
    }
    return root.toMap();
}

bool OpenCore::writeConfig(const QString &efi, const QVariantMap &config, QString *error) {
    const QString path = configPath(efi);
    // A dated copy first; the oldest copies beyond the limit go.
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    // Two changes within one millisecond still get a copy each.
    QString backup = path + ".backup-" + stamp;
    for (int n = 2; QFile::exists(backup); ++n)
        backup = path + ".backup-" + stamp + "-" + QString::number(n);
    if (QFile::exists(path) && !QFile::copy(path, backup)) {
        *error = QObject::tr("Could not keep a backup of config.plist");
        return false;
    }
    const QStringList old = backups(efi);
    for (int i = keptBackups; i < old.size(); ++i)
        QFile::remove(efi + "/OC/" + old[i]);

    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(Plist::serialize(config)) < 0 || !file.commit()) {
        *error = QObject::tr("Could not save config.plist: %1").arg(file.errorString());
        return false;
    }
    return true;
}

QVariantList OpenCore::kexts(const QString &efi, QString *error) {
    const QVariantMap config = readConfig(efi, error);
    if (config.isEmpty())
        return {};
    QVariantList result;
    for (const QVariant &value : kernelAdd(config)) {
        const QVariantMap entry = value.toMap();
        const QString bundle = entry.value("BundlePath").toString();
        result << QVariantMap{
            {"bundle", bundle},
            {"name", bundle.section('/', -1)},
            {"enabled", entry.value("Enabled").toBool()},
            {"present", QFileInfo(kextsDir(efi) + "/" + bundle).isDir()},
            {"plugin", bundle.contains('/')},
            {"comment", entry.value("Comment").toString()},
            {"minKernel", entry.value("MinKernel").toString()},
            {"maxKernel", entry.value("MaxKernel").toString()},
        };
    }
    return result;
}

bool OpenCore::addKext(const QString &efi, const QString &kextPath, QString *error) {
    const QFileInfo source(QDir::cleanPath(kextPath));
    if (!source.isDir() || source.suffix() != "kext" || !QFile::exists(source.filePath() + "/Contents/Info.plist")) {
        *error = QObject::tr("%1 is not a kext").arg(source.fileName());
        return false;
    }
    QVariantMap config = readConfig(efi, error);
    if (config.isEmpty())
        return false;

    // Copy beside the old one first, so a failed copy keeps the old kext.
    const QString name = source.fileName();
    const QString target = kextsDir(efi) + "/" + name;
    if (QDir::cleanPath(source.absoluteFilePath()) != QDir::cleanPath(target)) {
        const QString staging = target + ".new";
        QDir(staging).removeRecursively();
        if (!copyTree(source.absoluteFilePath(), staging, error)) {
            QDir(staging).removeRecursively();
            return false;
        }
        QDir(target).removeRecursively();
        if (!QDir().rename(staging, target)) {
            *error = QObject::tr("Could not move %1 into place").arg(name);
            return false;
        }
    }

    QVariantList add = kernelAdd(config);
    const QStringList bundles = bundlesIn(efi, name);
    // Already listed: enable it again and leave its place alone.
    bool listed = false;
    for (int i = 0; i < add.size(); ++i) {
        if (topKext(bundleOf(add[i])) == name) {
            QVariantMap entry = add[i].toMap();
            entry.insert("Enabled", true);
            add[i] = entry;
            listed = true;
        }
    }
    if (!listed) {
        // Load right after the last listed kext this one depends on.
        const QStringList needs = readInfo(target).value("OSBundleLibraries").toMap().keys();
        int position = 0;
        for (int i = 0; i < add.size(); ++i) {
            const QString id = readInfo(kextsDir(efi) + "/" + bundleOf(add[i])).value("CFBundleIdentifier").toString();
            if (!id.isEmpty() && needs.contains(id)) {
                position = i + 1;
                // Keep a parent's plug-ins together with it.
                while (position < add.size() && topKext(bundleOf(add[position])) == topKext(bundleOf(add[i])))
                    ++position;
            }
        }
        // A kext that needs nothing listed goes last, unless it is a
        // dependency itself (Lilu), which goes first.
        if (position == 0 && !needs.isEmpty() && name != "Lilu.kext")
            position = add.size();
        for (const QString &bundle : bundles)
            add.insert(position++, entryFor(efi, bundle));
    }
    setKernelAdd(config, add);
    return writeConfig(efi, config, error);
}

bool OpenCore::setKextEnabled(const QString &efi, int index, bool enabled, QString *error) {
    QVariantMap config = readConfig(efi, error);
    QVariantList add = kernelAdd(config);
    if (index < 0 || index >= add.size()) {
        if (error->isEmpty())
            *error = QObject::tr("That kext is no longer listed");
        return false;
    }
    QVariantMap entry = add[index].toMap();
    entry.insert("Enabled", enabled);
    add[index] = entry;
    setKernelAdd(config, add);
    return writeConfig(efi, config, error);
}

bool OpenCore::moveKext(const QString &efi, int index, int delta, QString *error) {
    QVariantMap config = readConfig(efi, error);
    QVariantList add = kernelAdd(config);
    const int target = index + delta;
    if (index < 0 || index >= add.size() || target < 0 || target >= add.size())
        return false;
    add.move(index, target);
    setKernelAdd(config, add);
    return writeConfig(efi, config, error);
}

bool OpenCore::removeKext(const QString &efi, int index, QString *error) {
    QVariantMap config = readConfig(efi, error);
    QVariantList add = kernelAdd(config);
    if (index < 0 || index >= add.size())
        return false;
    const QString bundle = bundleOf(add[index]);
    const QString top = topKext(bundle);
    const bool wholeKext = bundle == top;
    QVariantList kept;
    for (const QVariant &entry : add)
        if (wholeKext ? topKext(bundleOf(entry)) != top : bundleOf(entry) != bundle)
            kept << entry;
    setKernelAdd(config, kept);
    if (!writeConfig(efi, config, error))
        return false;
    if (wholeKext && QFileInfo(kextsDir(efi) + "/" + top).isDir()) {
        const QString removed = efi + "/OC/Kexts-removed";
        QDir().mkpath(removed);
        const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        QDir().rename(kextsDir(efi) + "/" + top, removed + "/" + stamp + "-" + top);
    }
    return true;
}

QString OpenCore::bootArgs(const QString &efi) {
    QString error;
    const QVariantMap config = readConfig(efi, &error);
    return config.value("NVRAM").toMap().value("Add").toMap().value(nvramGuid).toMap().value("boot-args").toString();
}

bool OpenCore::setBootArgs(const QString &efi, const QString &args, QString *error) {
    QVariantMap config = readConfig(efi, error);
    if (config.isEmpty())
        return false;
    QVariantMap nvram = config.value("NVRAM").toMap();
    QVariantMap add = nvram.value("Add").toMap();
    QVariantMap guid = add.value(nvramGuid).toMap();
    guid.insert("boot-args", args.simplified());
    add.insert(nvramGuid, guid);
    nvram.insert("Add", add);
    // Deleting the old value first is what makes OpenCore apply a new one.
    QVariantMap remove = nvram.value("Delete").toMap();
    QStringList keys = remove.value(nvramGuid).toStringList();
    if (!keys.contains("boot-args"))
        keys << "boot-args";
    remove.insert(nvramGuid, keys);
    nvram.insert("Delete", remove);
    config.insert("NVRAM", nvram);
    return writeConfig(efi, config, error);
}

QString OpenCore::productName(const QString &efi) {
    QString error;
    const QVariantMap config = readConfig(efi, &error);
    return config.value("PlatformInfo").toMap().value("Generic").toMap().value("SystemProductName").toString();
}

QStringList OpenCore::backups(const QString &efi) {
    QStringList names = QDir(efi + "/OC").entryList({"config.plist.backup-*"}, QDir::Files, QDir::Name);
    std::reverse(names.begin(), names.end());
    return names;
}

bool OpenCore::restoreBackup(const QString &efi, const QString &name, QString *error) {
    if (name.contains('/') || !name.startsWith("config.plist.backup-")) {
        *error = QObject::tr("Not a backup of config.plist");
        return false;
    }
    QFile file(efi + "/OC/" + name);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QObject::tr("Could not open %1").arg(name);
        return false;
    }
    QString parseError;
    const QVariant root = Plist::parse(file.readAll(), &parseError);
    if (root.typeId() != QMetaType::QVariantMap) {
        *error = QObject::tr("config.plist is not valid: %1").arg(parseError);
        return false;
    }
    return writeConfig(efi, root.toMap(), error);
}

QVariantList OpenCore::diagnose(const QString &efi) {
    QVariantList problems;
    auto problem = [&](const QString &kind, const QString &item) { problems << QVariantMap{{"kind", kind}, {"item", item}}; };
    QString error;
    const QVariantMap config = readConfig(efi, &error);
    if (config.isEmpty()) {
        problem("no-config", error);
        return problems;
    }
    QSet<QString> listedTop;
    QSet<QString> seenTop;
    for (const QVariant &value : kernelAdd(config)) {
        const QVariantMap entry = value.toMap();
        const QString bundle = entry.value("BundlePath").toString();
        const QString top = topKext(bundle);
        listedTop << top;
        if (!QFileInfo(kextsDir(efi) + "/" + bundle).isDir())
            problem("missing-kext", bundle);
        if (bundle != top && !seenTop.contains(top))
            problem("plugin-order", bundle);
        if (bundle == top)
            seenTop << top;
    }
    for (const QFileInfo &kext : QDir(kextsDir(efi)).entryInfoList({"*.kext"}, QDir::Dirs, QDir::Name))
        if (!listedTop.contains(kext.fileName()))
            problem("unlisted-kext", kext.fileName());
    for (const QVariant &value : config.value("UEFI").toMap().value("Drivers").toList()) {
        const QVariantMap driver = value.toMap();
        const QString path = driver.value("Path").toString();
        if (driver.value("Enabled").toBool() && !path.isEmpty() && !QFile::exists(efi + "/OC/Drivers/" + path))
            problem("missing-driver", path);
    }
    for (const QVariant &value : config.value("ACPI").toMap().value("Add").toList()) {
        const QVariantMap table = value.toMap();
        const QString path = table.value("Path").toString();
        if (table.value("Enabled").toBool() && !QFile::exists(efi + "/OC/ACPI/" + path))
            problem("missing-acpi", path);
    }
    return problems;
}
