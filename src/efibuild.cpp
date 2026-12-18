#include "efibuild.h"

#include "plist.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>

#include <QRandomGenerator>

namespace {

// The NVRAM GUID OpenCore reads boot-args and the picked language from.
const QString kBootGuid = QStringLiteral("7C436110-AB2A-4BBB-A880-FE41995C9F82");

// Runs a command, returns true on exit 0. Cancellation kills it between the
// polling steps so a long download can be stopped.
bool run(const QString &program, const QStringList &args, const std::atomic_bool &cancelled,
         QByteArray *out = nullptr, int timeoutMs = 600000) {
    QProcess process;
    process.setProcessChannelMode(out ? QProcess::SeparateChannels : QProcess::MergedChannels);
#ifdef Q_OS_WIN
    if (program == "unzip") {
        if (args.size() != 4 || !QDir().mkpath(args.last()))
            return false;
        process.start(QDir::rootPath() + "Windows/System32/tar.exe", {"-xf", args.at(1), "-C", args.last()});
    } else
#endif
    {
        process.start(program, args);
    }
    if (!process.waitForStarted(10000))
        return false;
    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning) {
        if (process.waitForFinished(200))
            break;
        if (cancelled.load() || timer.elapsed() > timeoutMs) {
            process.kill();
            process.waitForFinished(2000);
            return false;
        }
    }
    if (out)
        *out = process.readAllStandardOutput();
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

// Downloads a URL to a file. --fail turns an HTTP error into a non-zero exit.
// A generic User-Agent keeps the user's identity out of the request.
bool download(const QString &url, const QString &dest, const std::atomic_bool &cancelled) {
    return run("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools", "-o", dest, url}, cancelled);
}

// Finds a release asset whose name matches a regex, newest release first.
QString assetUrl(const QString &repo, const QString &assetRegex, const std::atomic_bool &cancelled, QString *digest = nullptr) {
    QByteArray body;
    const QString api = QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo);
    if (!run("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools",
                      "-H", "Accept: application/vnd.github+json", api}, cancelled, &body))
        return {};
    const QJsonArray assets = QJsonDocument::fromJson(body).object().value("assets").toArray();
    const QRegularExpression re(assetRegex);
    for (const QJsonValue &a : assets) {
        const QString name = a.toObject().value("name").toString();
        if (re.match(name).hasMatch()) {
            if (digest)
                *digest = a.toObject().value("digest").toString();
            return a.toObject().value("browser_download_url").toString();
        }
    }
    return {};
}

QString releaseTag(const QString &repo, const std::atomic_bool &cancelled) {
    QByteArray body;
    const QString api = QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo);
    if (!run("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools", api}, cancelled, &body))
        return {};
    return QJsonDocument::fromJson(body).object().value("tag_name").toString();
}

// Copies a directory tree. Qt has no recursive copy of its own.
bool copyTree(const QString &from, const QString &to) {
    QDir().mkpath(to);
    QDirIterator it(from, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    const int base = from.length();
    while (it.hasNext()) {
        const QString path = it.next();
        const QString rel = path.mid(base);
        const QString target = to + rel;
        if (QFileInfo(path).isDir())
            QDir().mkpath(target);
        else {
            QDir().mkpath(QFileInfo(target).absolutePath());
            if (!QFile::copy(path, target))
                return false;
        }
    }
    return true;
}

// Reads a kext bundle's CFBundleExecutable so Kernel > Add points at the
// right binary; a codeless kext (no executable) gets an empty ExecutablePath.
QString executablePath(const QString &bundle) {
    QFile info(bundle + "/Contents/Info.plist");
    if (!info.open(QIODevice::ReadOnly))
        return {};
    const QVariantMap map = Plist::parse(info.readAll()).toMap();
    const QString exec = map.value("CFBundleExecutable").toString();
    if (exec.isEmpty() || !QFileInfo::exists(bundle + "/Contents/MacOS/" + exec))
        return {};
    return "Contents/MacOS/" + exec;
}

// A value from the quirks database is applied only when it is a concrete
// setting. Advisory strings ("true if VT-d enabled…") are left at the
// Sample.plist default; the handful of real string settings pass through.
bool usableQuirk(const QString &key, const QVariant &value) {
    if (value.typeId() == QMetaType::Bool || value.typeId() == QMetaType::LongLong
        || value.typeId() == QMetaType::Int || value.typeId() == QMetaType::Double)
        return true;
    static const QStringList stringKeys{"Vault", "SecureBootModel", "PickerMode",
                                        "PickerVariant", "HibernateMode", "UpdateSMBIOSMode"};
    return value.typeId() == QMetaType::QString && stringKeys.contains(key);
}

// Merges a quirks section into the right place in config.plist.
void applySection(QVariantMap &config, const QString &name, const QVariantMap &values) {
    static const QHash<QString, QStringList> paths{
        {"Booter", {"Booter", "Quirks"}},   {"Kernel", {"Kernel", "Quirks"}},
        {"UEFI", {"UEFI", "Quirks"}},        {"Misc.Security", {"Misc", "Security"}},
        {"Misc.Boot", {"Misc", "Boot"}},     {"Misc.Debug", {"Misc", "Debug"}},
    };
    if (name == "NVRAM") {
        // The _base NVRAM block is the boot-args GUID's own keys.
        QVariantMap nvram = config.value("NVRAM").toMap();
        QVariantMap add = nvram.value("Add").toMap();
        QVariantMap guid = add.value(kBootGuid).toMap();
        for (auto it = values.begin(); it != values.end(); ++it)
            if (guid.contains(it.key()) && usableQuirk(it.key(), it.value()))
                guid.insert(it.key(), it.value());
        add.insert(kBootGuid, guid);
        nvram.insert("Add", add);
        config.insert("NVRAM", nvram);
        return;
    }
    const QStringList path = paths.value(name);
    if (path.isEmpty())
        return;
    QVariantMap top = config.value(path[0]).toMap();
    QVariantMap leaf = top.value(path[1]).toMap();
    // Only keys OpenCore's own sample already has: this drops settings a newer
    // OpenCore dropped from its schema (e.g. DummyPowerManagement), which
    // ocvalidate would reject, without needing to track each release by hand.
    for (auto it = values.begin(); it != values.end(); ++it)
        if (leaf.contains(it.key()) && usableQuirk(it.key(), it.value()))
            leaf.insert(it.key(), it.value());
    top.insert(path[1], leaf);
    config.insert(path[0], top);
}

} // namespace

namespace EfiBuild {

QVariantList amdCorePatches(const QVariantList &patches, int physicalCores) {
    QVariantList out;
    const char count = static_cast<char>(physicalCores > 0 ? physicalCores : 1);
    for (const QVariant &v : patches) {
        QVariantMap patch = v.toMap();
        if (patch.value("Comment").toString().contains("cpuid_cores_per_package")) {
            QByteArray replace = patch.value("Replace").toByteArray();
            if (replace.size() > 1)
                replace[1] = count;        // the byte the algrey patch leaves at 0
            patch.insert("Replace", replace);
        }
        // OpenCore wants Enabled present and true.
        patch.insert("Enabled", true);
        out << patch;
    }
    return out;
}

QVariantMap assembleConfig(const QVariantMap &sample, const QVariantMap &quirks,
                           const QString &platform, const QString &bootArgs,
                           const QString &smbios, const QVariantList &kextAdd,
                           const QStringList &acpiFiles, const QStringList &drivers,
                           const QVariantList &amdPatches, const QString &serial,
                           const QString &mlb, const QString &uuid, const QByteArray &rom) {
    QVariantMap config = sample;

    // Quirks: the common base, then the platform's own.
    const QStringList sections{"ACPI", "Booter", "Kernel", "UEFI",
                               "Misc.Security", "Misc.Boot", "Misc.Debug", "NVRAM"};
    for (const QString &which : {QStringLiteral("_base"), platform}) {
        const QVariantMap set = quirks.value(which).toMap();
        for (const QString &name : sections)
            if (set.contains(name))
                applySection(config, name, set.value(name).toMap());
    }

    // Kexts, in load order.
    QVariantMap kernel = config.value("Kernel").toMap();
    kernel.insert("Add", kextAdd);
    kernel.insert("Patch", amdPatches);
    config.insert("Kernel", kernel);

    // ACPI tables.
    QVariantList acpiAdd;
    for (const QString &file : acpiFiles)
        acpiAdd << QVariantMap{{"Comment", file}, {"Enabled", true}, {"Path", file}};
    QVariantMap acpi = config.value("ACPI").toMap();
    acpi.insert("Add", acpiAdd);
    config.insert("ACPI", acpi);

    // UEFI drivers.
    QVariantList driverAdd;
    for (const QString &file : drivers)
        driverAdd << QVariantMap{{"Arguments", QString()}, {"Comment", file}, {"Enabled", true},
                                 {"HideVerbose", false}, {"LoadEarly", false}, {"Path", file}};
    QVariantMap uefi = config.value("UEFI").toMap();
    uefi.insert("Drivers", driverAdd);
    config.insert("UEFI", uefi);

    // Boot arguments and the keyboard language, in NVRAM.
    QVariantMap nvram = config.value("NVRAM").toMap();
    QVariantMap add = nvram.value("Add").toMap();
    QVariantMap guid = add.value(kBootGuid).toMap();
    guid.insert("boot-args", bootArgs);
    guid.insert("prev-lang:kbd", QByteArray("en-US:0"));
    add.insert(kBootGuid, guid);
    nvram.insert("Add", add);
    config.insert("NVRAM", nvram);

    // The machine's identity.
    QVariantMap platformInfo = config.value("PlatformInfo").toMap();
    QVariantMap generic = platformInfo.value("Generic").toMap();
    generic.insert("SystemProductName", smbios);
    generic.insert("SystemSerialNumber", serial);
    generic.insert("MLB", mlb);
    generic.insert("SystemUUID", uuid);
    generic.insert("ROM", rom);
    generic.insert("SpoofVendor", true);
    platformInfo.insert("Generic", generic);
    platformInfo.insert("Automatic", true);
    platformInfo.insert("UpdateDataHub", true);
    platformInfo.insert("UpdateNVRAM", true);
    platformInfo.insert("UpdateSMBIOS", true);
    platformInfo.insert("UpdateSMBIOSMode", QStringLiteral("Create"));
    config.insert("PlatformInfo", platformInfo);

    return config;
}

Outcome build(const QVariantMap &report, const QVariantMap &db, const QString &destDir,
              const Progress &progress, const std::atomic_bool &cancelled) {
    Outcome result;
    auto fail = [&](const QString &message) {
        result.ok = false;
        result.error = message;
        return result;
    };
    auto step = [&](const QString &stage, int percent, const QString &detail = {}) {
        if (progress)
            progress(stage, percent, detail);
    };
    const auto stopped = [&] { return cancelled.load(); };

    QTemporaryDir work;
    if (!work.isValid())
        return fail(QObject::tr("Could not create a working folder"));
    const QString root = work.path();

    // 1. OpenCore itself.
    step(QObject::tr("Downloading OpenCore…"), 2, QStringLiteral("acidanthera/OpenCorePkg"));
    QString digest;
    const QString ocUrl = assetUrl("acidanthera/OpenCorePkg", "-RELEASE\\.zip$", cancelled, &digest);
    if (ocUrl.isEmpty())
        return fail(QObject::tr("Could not find the latest OpenCore release"));
    result.ocVersion = releaseTag("acidanthera/OpenCorePkg", cancelled);
    const QString ocZip = root + "/opencore.zip";
    if (!download(ocUrl, ocZip, cancelled))
        return stopped() ? fail(QString()) : fail(QObject::tr("Could not download OpenCore"));
    QFile archive(ocZip);
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    if (!archive.open(QIODevice::ReadOnly) || !checksum.addData(&archive)
        || digest != "sha256:" + QString::fromLatin1(checksum.result().toHex()))
        return fail(QObject::tr("The downloaded file failed its integrity check. Nothing was changed."));
    archive.close();
    const QString ocDir = root + "/opencore";
    if (!run("unzip", {"-oq", ocZip, "-d", ocDir}, cancelled))
        return fail(QObject::tr("Could not unpack OpenCore"));

    // Lay out the EFI from the X64 skeleton, cleaned of the sample payload.
    const QString efi = destDir + "/EFI";
    QDir(efi).removeRecursively();
    if (!copyTree(ocDir + "/X64/EFI", efi))
        return fail(QObject::tr("Could not lay out the EFI folder"));
    const QString oc = efi + "/OC";
    for (const QString &sub : {QStringLiteral("Kexts"), QStringLiteral("ACPI")}) {
        QDir(oc + "/" + sub).removeRecursively();
        QDir().mkpath(oc + "/" + sub);
    }
    // Keep only the drivers we list; OpenRuntime.efi is already there.
    const QString driversDir = oc + "/Drivers";
    for (const QFileInfo &fi : QDir(driversDir).entryInfoList(QDir::Files))
        if (fi.fileName() != "OpenRuntime.efi")
            QFile::remove(fi.absoluteFilePath());

    if (stopped())
        return fail(QString());

    // 2. HfsPlus.efi, so macOS volumes are visible in the boot picker.
    step(QObject::tr("Downloading the boot files…"), 10, QStringLiteral("HfsPlus.efi"));
    QStringList drivers{"OpenRuntime.efi"};
    if (download("https://github.com/acidanthera/OcBinaryData/raw/master/Drivers/HfsPlus.efi",
                 driversDir + "/HfsPlus.efi", cancelled))
        drivers << "HfsPlus.efi";
    else
        result.notes << QObject::tr("HfsPlus.efi could not be downloaded; macOS volumes may not show in the picker.");

    // 3. The kexts the report asks for (skipping the manual ones).
    const QVariantList kexts = report.value("kexts").toList();
    const QVariantMap kextDb = db.value("kexts").toMap();
    QVariantList kextAdd;
    int done = 0;
    for (const QVariant &k : kexts) {
        if (stopped())
            return fail(QString());
        const QVariantMap entry = k.toMap();
        const QString name = entry.value("name").toString();
        if (entry.value("manual").toBool()) {
            result.manual << name;
            continue;
        }
        const QVariantMap meta = kextDb.value(name).toMap();
        const QString repo = meta.value("repo").toString();
        const QString asset = meta.value("asset").toString();
        const int percent = 15 + (55 * done++) / qMax(1, kexts.size());
        step(QObject::tr("Downloading the kexts…"), percent, name);
        // Some kexts (AppleMCEReporterDisabler) aren't a GitHub release but a
        // file attached to an issue; the database gives those a direct URL.
        const QString direct = meta.value("downloadUrl").toString();
        if (repo.isEmpty() && direct.isEmpty())
            continue;
        const QString url = !direct.isEmpty() ? direct
                          : assetUrl(repo, asset.isEmpty() ? QStringLiteral("\\.zip$") : asset, cancelled);
        if (url.isEmpty()) {
            result.notes << QObject::tr("%1 could not be downloaded; add it by hand.").arg(name);
            result.manual << name;
            continue;
        }
        const QString zip = root + "/" + name + ".zip";
        const QString into = root + "/kext-" + name;
        if (!download(url, zip, cancelled) || !run("unzip", {"-oq", zip, "-d", into}, cancelled)) {
            result.notes << QObject::tr("%1 could not be downloaded; add it by hand.").arg(name);
            result.manual << name;
            continue;
        }
        // Copy each bundle the database names into OC/Kexts.
        for (const QVariant &b : meta.value("bundles").toList()) {
            const QString bundle = b.toString();
            QString found;
            QDirIterator di(into, QStringList{bundle}, QDir::Dirs, QDirIterator::Subdirectories);
            // Prefer a bundle not inside a Debug/dSYM path.
            while (di.hasNext()) {
                const QString candidate = di.next();
                if (!candidate.contains("dSYM") && (found.isEmpty() || !candidate.contains("Debug")))
                    found = candidate;
            }
            if (found.isEmpty())
                continue;
            const QString dest = oc + "/Kexts/" + bundle;
            copyTree(found, dest);
            kextAdd << QVariantMap{{"Arch", QStringLiteral("Any")}, {"BundlePath", bundle},
                                   {"Comment", name}, {"Enabled", true},
                                   {"ExecutablePath", executablePath(dest)},
                                   {"MaxKernel", QString()}, {"MinKernel", QString()},
                                   {"PlistPath", QStringLiteral("Contents/Info.plist")}};
        }
    }

    if (stopped())
        return fail(QString());

    // 4. ACPI tables for the platform.
    const QString platform = report.value("config").toString();
    step(QObject::tr("Downloading the ACPI tables…"), 72, platform);
    QStringList acpiFiles;
    const QVariantList acpiList = db.value("acpi").toMap().value("platforms").toMap().value(platform).toList();
    for (const QVariant &a : acpiList) {
        const QVariantMap table = a.toMap();
        if (table.value("optional").toBool())
            continue;        // optional tables need judgement; leave them out
        const QString file = table.value("name").toString() + ".aml";
        if (download(table.value("url").toString(), oc + "/ACPI/" + file, cancelled))
            acpiFiles << file;
    }

    // 5. AMD kernel patches, with the core count set.
    QVariantList amdPatches;
    if (report.value("amd").toBool()) {
        step(QObject::tr("Downloading the AMD patches…"), 78, QStringLiteral("AMD_Vanilla"));
        const QString patchFile = root + "/amd.plist";
        if (download("https://github.com/AMD-OSX/AMD_Vanilla/raw/master/patches.plist", patchFile, cancelled)) {
            QFile f(patchFile);
            if (f.open(QIODevice::ReadOnly)) {
                const QVariantList raw = Plist::parse(f.readAll()).toMap()
                                             .value("Kernel").toMap().value("Patch").toList();
                amdPatches = amdCorePatches(raw, report.value("cores").toInt());
            }
        }
        if (amdPatches.isEmpty())
            return fail(QObject::tr("Could not fetch the AMD kernel patches, which this CPU needs"));
    }

    if (stopped())
        return fail(QString());

    // 6. SMBIOS identity from macserial.
    step(QObject::tr("Generating the machine identity…"), 85, report.value("smbios").toString());
#if defined(Q_OS_WIN)
    const QString macserial = ocDir + "/Utilities/macserial/macserial.exe";
#elif defined(Q_OS_MACOS)
    const QString macserial = ocDir + "/Utilities/macserial/macserial";
#else
    const QString macserial = ocDir + "/Utilities/macserial/macserial.linux";
#endif
    QFile::setPermissions(macserial, QFile::permissions(macserial) | QFileDevice::ExeOwner);
    QByteArray serialOut;
    QString serial, mlb;
    if (run(macserial, {"--model", report.value("smbios").toString(), "--num", "1"}, cancelled, &serialOut)) {
        const QString line = QString::fromLatin1(serialOut).trimmed().section('\n', 0, 0);
        serial = line.section('|', 0, 0).trimmed();
        mlb = line.section('|', 1, 1).trimmed();
    }
    if (serial.isEmpty())
        return fail(QObject::tr("Could not generate the machine's serial number"));
    const QString uuid = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QByteArray rom(6, 0);
    for (int i = 0; i < 6; ++i)
        rom[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
    rom[0] = rom[0] & static_cast<char>(0xFE);   // a locally administered unicast address

    // 7. config.plist.
    step(QObject::tr("Writing config.plist…"), 92);
    QFile sampleFile(ocDir + "/Docs/Sample.plist");
    if (!sampleFile.open(QIODevice::ReadOnly))
        return fail(QObject::tr("Could not read the OpenCore sample config"));
    QString parseError;
    const QVariantMap sample = Plist::parse(sampleFile.readAll(), &parseError).toMap();
    if (sample.isEmpty())
        return fail(QObject::tr("Could not read the OpenCore sample config: %1").arg(parseError));
    const QVariantMap config = assembleConfig(sample, db.value("quirks").toMap(), platform,
                                              report.value("bootArgs").toString(),
                                              report.value("smbios").toString(), kextAdd,
                                              acpiFiles, drivers, amdPatches, serial, mlb, uuid, rom);
    QFile configFile(oc + "/config.plist");
    if (!configFile.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || configFile.write(Plist::serialize(config)) < 0)
        return fail(QObject::tr("Could not write config.plist"));
    configFile.close();

    // 8. Validate, as a courtesy; a warning here is not fatal.
    step(QObject::tr("Checking the EFI…"), 97);
#if defined(Q_OS_WIN)
    const QString ocvalidate = ocDir + "/Utilities/ocvalidate/ocvalidate.exe";
#elif defined(Q_OS_MACOS)
    const QString ocvalidate = ocDir + "/Utilities/ocvalidate/ocvalidate";
#else
    const QString ocvalidate = ocDir + "/Utilities/ocvalidate/ocvalidate.linux";
#endif
    if (QFileInfo::exists(ocvalidate)) {
        QFile::setPermissions(ocvalidate, QFile::permissions(ocvalidate) | QFileDevice::ExeOwner);
        QByteArray report2;
        if (!run(ocvalidate, {oc + "/config.plist"}, cancelled, &report2))
            result.notes << QObject::tr("ocvalidate reported problems; the EFI may still boot, but check it against the Dortania guide.");
    }

    step(QObject::tr("Done."), 100);
    result.ok = true;
    result.efiPath = efi;
    return result;
}

} // namespace EfiBuild
