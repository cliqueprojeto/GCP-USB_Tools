#include "hardwarereport.h"
#include "portalfilepicker.h"
#include "efisnapshot.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <fcntl.h>
#include <unistd.h>

#include "backend.h"
#include "devices.h"
#include "efimanager.h"
#include "efibuild.h"
#include "hackmatch.h"
#include "hwscan.h"
#include "passwordtools.h"
#include "plist.h"
#include "helper.h"
#include "imageinfo.h"
#include "opencore.h"
#include "plist.h"
#include "theme.h"
#include "aiassistant.h"
#include "translator.h"
#include "updater.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}


// A machine like the one this app was written on: an internal SATA disk with
// the system inside LUKS, a second internal NVMe, and a USB stick.
const char *machine = R"({"blockdevices":[
 {"name":"sda","path":"/dev/sda","size":240057409536,"model":"KINGSTON SA400","vendor":"ATA","tran":"sata","rm":false,"hotplug":false,"type":"disk","mountpoints":[null],
  "children":[
   {"name":"sda1","path":"/dev/sda1","size":2147483648,"type":"part","mountpoints":["/boot"],"fstype":"vfat","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","label":null},
   {"name":"sda2","path":"/dev/sda2","size":237000000000,"type":"part","mountpoints":[null],"fstype":"crypto_LUKS",
    "children":[{"name":"root","path":"/dev/mapper/root","size":237000000000,"type":"crypt","mountpoints":["/home","/"]}]}]},
 {"name":"nvme0n1","path":"/dev/nvme0n1","size":256060514304,"model":"SSSTC CL1-4D256","tran":"nvme","rm":false,"hotplug":false,"type":"disk","mountpoints":[null],
  "children":[{"name":"nvme0n1p1","path":"/dev/nvme0n1p1","size":1073741824,"type":"part","mountpoints":["/mnt/efi"],"fstype":"vfat","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","label":"EFI"}]},
 {"name":"sdb","path":"/dev/sdb","size":15938355200,"model":"DataTraveler 3.0","vendor":"Kingston","tran":"usb","rm":true,"hotplug":true,"type":"disk","mountpoints":[null],
  "children":[{"name":"sdb1","path":"/dev/sdb1","size":15937306624,"type":"part","mountpoints":["/run/media/u/STICK"],"fstype":"exfat","parttype":"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7","label":"STICK"}]},
 {"name":"zram0","path":"/dev/zram0","size":8589934592,"type":"disk","mountpoints":["[SWAP]"]}
]})";

// A minimal OpenCore EFI: Lilu and AppleALC listed, with their bundles.
void makeKext(const QString &dir, const QString &name, const QString &id, const QStringList &needs, bool code = true) {
    QDir().mkpath(dir + "/" + name + "/Contents/MacOS");
    QVariantMap libraries;
    for (const QString &need : needs)
        libraries.insert(need, "1.0");
    const QString exe = name.section('.', 0, 0);
    QVariantMap info{{"CFBundleIdentifier", id}, {"OSBundleLibraries", libraries}};
    if (code) {
        info.insert("CFBundleExecutable", exe);
        write(dir + "/" + name + "/Contents/MacOS/" + exe, "binary");
    }
    write(dir + "/" + name + "/Contents/Info.plist", Plist::serialize(info));
}

QVariantMap kextEntry(const QString &bundle) {
    return {{"Arch", "Any"}, {"BundlePath", bundle}, {"Comment", ""}, {"Enabled", true},
            {"ExecutablePath", "Contents/MacOS/" + bundle.section('.', 0, 0)}, {"MaxKernel", ""}, {"MinKernel", ""},
            {"PlistPath", "Contents/Info.plist"}};
}

QString makeEfi(const QString &root) {
    const QString efi = root + "/EFI";
    QDir().mkpath(efi + "/OC/Kexts");
    QDir().mkpath(efi + "/OC/Drivers");
    QDir().mkpath(efi + "/OC/ACPI");
    makeKext(efi + "/OC/Kexts", "Lilu.kext", "as.vit9696.Lilu", {"com.apple.kpi.bsd"});
    makeKext(efi + "/OC/Kexts", "AppleALC.kext", "as.vit9696.AppleALC", {"as.vit9696.Lilu"});
    write(efi + "/OC/Drivers/OpenRuntime.efi", "x");
    const QVariantMap config{
        {"ACPI", QVariantMap{{"Add", QVariantList{QVariantMap{{"Enabled", true}, {"Path", "SSDT-EC.aml"}}}}}},
        {"Kernel", QVariantMap{{"Add", QVariantList{kextEntry("Lilu.kext"), kextEntry("AppleALC.kext")}}}},
        {"NVRAM", QVariantMap{{"Add", QVariantMap{{"7C436110-AB2A-4BBB-A880-FE41995C9F82", QVariantMap{{"boot-args", "alcid=101"}}}}},
                              {"Delete", QVariantMap{}}}},
        {"PlatformInfo", QVariantMap{{"Generic", QVariantMap{{"SystemProductName", "MacBookPro16,3"}, {"ROM", QByteArray("\x11\x22\x33\x44\x55\x66", 6)}}}}},
        {"UEFI", QVariantMap{{"Drivers", QVariantList{QVariantMap{{"Enabled", true}, {"Path", "OpenRuntime.efi"}}}}}},
    };
    write(efi + "/OC/config.plist", Plist::serialize(config));
    return efi;
}

QStringList bundles(const QString &efi) {
    QString error;
    QStringList names;
    for (const QVariant &kext : OpenCore::kexts(efi, &error))
        names << kext.toMap().value("bundle").toString();
    return names;
}

// A stand-in for "pkexec gcp-usb-tools --helper": prints what the real helper would.
QString fakeHelper(const QString &dir, const QByteArray &lines, int exitCode) {
    const QString path = dir + "/helper";
    write(path, "#!/bin/bash\necho \"$@\" > '" + dir.toUtf8() + "/args'\nprintf '" + lines + "'\nexit " + QByteArray::number(exitCode) + "\n");
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

} // namespace

class GCPUSBTOOLSTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void plistKeepsEveryType() {
        const QVariantMap original{{"text", "a<b"}, {"data", QByteArray("\x00\xff", 2)}, {"number", qlonglong(42)},
                                   {"yes", true}, {"no", false}, {"list", QVariantList{"x", qlonglong(1)}}};
        QString error;
        const QVariant back = Plist::parse(Plist::serialize(original), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(back.toMap(), original);
        QCOMPARE(back.toMap().value("data").typeId(), int(QMetaType::QByteArray));
        QVERIFY(Plist::parse("<html/>", &error).isNull());
        QVERIFY(!error.isEmpty());
    }

    void devicesNeverOfferTheSystemDisk() {
        const QVariantList drives = Devices::parse(machine);
        QCOMPARE(drives.size(), 3);  // zram is memory, not a drive
        QVariantMap byName;
        for (const QVariant &drive : drives)
            byName.insert(drive.toMap().value("name").toString(), drive);
        QVERIFY(byName.value("sda").toMap().value("system").toBool());  // / inside LUKS
        QVERIFY(!byName.value("nvme0n1").toMap().value("system").toBool());
        QVERIFY(!byName.value("nvme0n1").toMap().value("removable").toBool());
        QVERIFY(byName.value("sdb").toMap().value("removable").toBool());
        QCOMPARE(Devices::efiPartitions(drives).size(), 2);
        QCOMPARE(Devices::partitionPath("/dev/sdb", 1), QString("/dev/sdb1"));
        QCOMPARE(Devices::partitionPath("/dev/nvme0n1", 2), QString("/dev/nvme0n1p2"));
        QVERIFY(Devices::isDiskPath("/dev/sdb"));
        QVERIFY(!Devices::isDiskPath("/dev/sdb1"));
        QVERIFY(!Devices::isDiskPath("/dev/sdb; rm -rf /"));
    }

    void backendShowsOnlySafeDrives() {
        Backend backend(nullptr, false);
        backend.applyLsblk(machine);
        QCOMPARE(backend.drives().size(), 1);
        QCOMPARE(backend.drive().value("path").toString(), QString("/dev/sdb"));
        backend.setShowInternal(true);
        QCOMPARE(backend.drives().size(), 2);  // the NVMe appears, the system disk never
        QCOMPARE(backend.drive().value("path").toString(), QString("/dev/sdb"));
        backend.setShowInternal(false);
        QCOMPARE(backend.drives().size(), 1);
    }

    void openOpenCoreEfiOpensTheNvmeEfi() {
        // Like the user's machine: the system ESP (sda1, at /boot) holds no
        // OpenCore, the NVMe ESP holds a real one. The auto-open must pass over
        // the system disk and open the NVMe's already-mounted EFI folder.
        QTemporaryDir dir;
        makeEfi(dir.path());  // dir/EFI/OC/config.plist
        const QString json = QString(R"({"blockdevices":[
         {"name":"sda","path":"/dev/sda","size":240057409536,"model":"KINGSTON","tran":"sata","type":"disk","mountpoints":[null],
          "children":[
           {"name":"sda1","path":"/dev/sda1","size":2147483648,"type":"part","mountpoints":["/boot"],"fstype":"vfat","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","label":null},
           {"name":"sda2","path":"/dev/sda2","size":237000000000,"type":"part","mountpoints":[null],"fstype":"crypto_LUKS",
            "children":[{"name":"root","path":"/dev/mapper/root","size":237000000000,"type":"crypt","mountpoints":["/"]}]}]},
         {"name":"nvme0n1","path":"/dev/nvme0n1","size":256060514304,"model":"SSSTC","tran":"nvme","type":"disk","mountpoints":[null],
          "children":[{"name":"nvme0n1p1","path":"/dev/nvme0n1p1","size":1073741824,"type":"part","mountpoints":["%1"],"fstype":"vfat","parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","label":"EFI"}]}
        ]})").arg(dir.path());
        Backend backend(nullptr, false);
        backend.applyLsblk(json.toUtf8());
        QSignalSpy opened(&backend, &Backend::efiMounted);
        backend.openOpenCoreEfi();
        QCOMPARE(opened.count(), 1);
        // The mountpoint is emitted; the EFI page resolves it to the EFI folder.
        QCOMPARE(opened.at(0).at(0).toString(), dir.path());
    }

    void updaterComparesVersions() {
        QVERIFY(Updater::isNewer("1.0.0", "1.0.1"));
        QVERIFY(Updater::isNewer("1.0.0", "v1.1.0"));
        QVERIFY(Updater::isNewer("1.0.0", "2.0.0"));
        QVERIFY(Updater::isNewer("1.0", "1.0.1"));
        QVERIFY(Updater::isNewer("1.0.0", "1.0.1-beta"));  // the -suffix is ignored
        QVERIFY(!Updater::isNewer("1.0.1", "1.0.1"));
        QVERIFY(!Updater::isNewer("1.0.1", "1.0.0"));
        QVERIFY(!Updater::isNewer("2.0.0", "1.9.9"));
    }

    void updaterParsesTheLatestRelease() {
        // No "//" in these raw strings: moc, which can't read raw string
        // literals, would treat it as a comment and swallow the line.
        const QByteArray json = R"({
          "tag_name": "v1.0.1", "draft": false, "prerelease": false,
          "body": "What changed",
          "assets": [
            {"name": "gcp-usb-tools-1.0.1-linux-x86_64.tar.gz", "size": 620000, "browser_download_url": "u-tar"},
            {"name": "gcp-usb-tools-1.0.1-linux-x86_64.tar.gz.sha256", "size": 100, "browser_download_url": "u-sha"}
          ]})";
        const Updater::Latest l = Updater::parseLatest(json);
        QCOMPARE(l.version, QString("1.0.1"));
        QCOMPARE(l.notes, QString("What changed"));
        QCOMPARE(l.tarUrl, QString("u-tar"));
        QCOMPARE(l.shaUrl, QString("u-sha"));
        QCOMPARE(l.tarSize, qint64(620000));
        // A pre-release is never offered.
        QVERIFY(Updater::parseLatest(R"({"tag_name":"v2.0.0","prerelease":true,"assets":[]})").version.isEmpty());
    }

    void updaterChecksAgainstAFakeRelease() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/latest.json",
            R"({"tag_name":"v9.9.9","body":"notes","assets":[
               {"name":"gcp-usb-tools-9.9.9-linux-x86_64.tar.gz","size":10,"browser_download_url":"u-tar"},
               {"name":"gcp-usb-tools-9.9.9-linux-x86_64.tar.gz.sha256","size":10,"browser_download_url":"u-sha"}]})"));
        Updater updater("1.0.0");
        updater.setApiUrl("file://" + dir.path() + "/latest.json");
        updater.check();
        QTRY_COMPARE(updater.state(), int(Updater::Available));
        QCOMPARE(updater.latestVersion(), QString("9.9.9"));

        // The same version is reported as up to date, not as an update.
        Updater same("9.9.9");
        same.setApiUrl("file://" + dir.path() + "/latest.json");
        same.check();
        QTRY_COMPARE(same.state(), int(Updater::UpToDate));
    }

    void updaterDownloadsVerifiesAndInstalls() {
        QTemporaryDir dir;
        // A release tarball packed like the real one (a top folder with its
        // installer); the installer just leaves a marker we can check for.
        const QString marker = dir.path() + "/installed";
        const QString pkg = dir.path() + "/gcp-usb-tools-9.9.9-linux-x86_64";
        QDir().mkpath(pkg);
        QVERIFY(write(pkg + "/instalar.sh", "#!/bin/bash\necho ok > '" + marker.toUtf8() + "'\n"));
        QProcess tar;
        tar.start("tar", {"-czf", dir.path() + "/app.tar.gz", "-C", dir.path(), "gcp-usb-tools-9.9.9-linux-x86_64"});
        QVERIFY(tar.waitForFinished());
        QProcess sum;
        sum.start("sha256sum", {dir.path() + "/app.tar.gz"});
        QVERIFY(sum.waitForFinished());
        QVERIFY(write(dir.path() + "/app.sha256", sum.readAllStandardOutput()));
        // The "file://" URLs are built here, not inside the raw string, so moc
        // never sees a "//" to mistake for a comment.
        QVERIFY(write(dir.path() + "/latest.json", QString(
            R"({"tag_name":"v9.9.9","body":"n","assets":[
               {"name":"a.tar.gz","size":%1,"browser_download_url":"%2"},
               {"name":"a.tar.gz.sha256","size":90,"browser_download_url":"%3"}]})")
            .arg(QFileInfo(dir.path() + "/app.tar.gz").size())
            .arg("file://" + dir.path() + "/app.tar.gz")
            .arg("file://" + dir.path() + "/app.sha256").toUtf8()));

        Updater updater("1.0.0");
        updater.setApiUrl("file://" + dir.path() + "/latest.json");
        updater.check();
        QTRY_COMPARE(updater.state(), int(Updater::Available));
        updater.downloadAndApply();
        QTRY_COMPARE_WITH_TIMEOUT(updater.state(), int(Updater::Ready), 15000);
        QVERIFY(QFileInfo::exists(marker));
    }

    void updaterRefusesATamperedPackage() {
        QTemporaryDir dir;
        const QString pkg = dir.path() + "/gcp-usb-tools-9.9.9-linux-x86_64";
        QDir().mkpath(pkg);
        QVERIFY(write(pkg + "/instalar.sh", "#!/bin/bash\nexit 0\n"));
        QProcess tar;
        tar.start("tar", {"-czf", dir.path() + "/app.tar.gz", "-C", dir.path(), "gcp-usb-tools-9.9.9-linux-x86_64"});
        QVERIFY(tar.waitForFinished());
        // A wrong checksum must stop the install, not pass it through.
        QVERIFY(write(dir.path() + "/app.sha256",
                      "0000000000000000000000000000000000000000000000000000000000000000  app.tar.gz\n"));
        QVERIFY(write(dir.path() + "/latest.json", QString(
            R"({"tag_name":"v9.9.9","assets":[
               {"name":"a.tar.gz","size":10,"browser_download_url":"%1"},
               {"name":"a.tar.gz.sha256","size":90,"browser_download_url":"%2"}]})")
            .arg("file://" + dir.path() + "/app.tar.gz")
            .arg("file://" + dir.path() + "/app.sha256").toUtf8()));
        Updater updater("1.0.0");
        updater.setApiUrl("file://" + dir.path() + "/latest.json");
        updater.check();
        QTRY_COMPARE(updater.state(), int(Updater::Available));
        updater.downloadAndApply();
        QTRY_COMPARE_WITH_TIMEOUT(updater.state(), int(Updater::Failed), 15000);
    }

    void imagesAreRecognised() {
        QTemporaryDir dir;
        QByteArray iso(0x9000, '\0');
        iso.replace(0x8001, 5, "CD001");
        iso.replace(0x8028, 15, "CCCOMA_X64FRE_P");
        QVERIFY(write(dir.filePath("win.iso"), iso));
        QVariantMap info = ImageInfo::inspect(dir.filePath("win.iso"));
        QCOMPARE(info.value("kind").toString(), QString("iso"));
        QVERIFY(info.value("windows").toBool());
        QVERIFY(!info.value("hybrid").toBool());

        iso[510] = char(0x55);
        iso[511] = char(0xAA);
        iso.replace(0x8028, 15, "ARCH_202612    ");
        QVERIFY(write(dir.filePath("arch.iso"), iso));
        info = ImageInfo::inspect(dir.filePath("arch.iso"));
        QVERIFY(info.value("hybrid").toBool());
        QVERIFY(!info.value("windows").toBool());
        QCOMPARE(info.value("volumeLabel").toString(), QString("ARCH_202612"));

        QVERIFY(write(dir.filePath("pi.img.xz"), QByteArray("\xFD" "7zXZ\0\0rest", 12)));
        QCOMPARE(ImageInfo::inspect(dir.filePath("pi.img.xz")).value("compression").toString(), QString("xz"));
        QCOMPARE(ImageInfo::decompressor("xz", "/a b").first(), QString("xz"));
    }

    void copyStreamHashesWhatItCopies() {
        QTemporaryDir dir;
        QByteArray data(9 * 1024 * 1024 + 7, '\0');
        for (int i = 0; i < data.size(); ++i)
            data[i] = char(i * 31);
        QVERIFY(write(dir.filePath("in"), data));
        const int in = ::open(QFile::encodeName(dir.filePath("in")).constData(), O_RDONLY);
        const int out = ::open(QFile::encodeName(dir.filePath("out")).constData(), O_WRONLY | O_CREAT, 0644);
        const Helper::CopyResult result = Helper::copyStream(in, out, data.size(), nullptr, nullptr);
        ::close(in);
        ::close(out);
        QVERIFY(result.ok);
        QCOMPARE(result.bytes, qint64(data.size()));
        QCOMPARE(result.sha256, QCryptographicHash::hash(data, QCryptographicHash::Sha256));
        QFile copy(dir.filePath("out"));
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), data);
    }

    void kextLoadsAfterWhatItNeeds() {
        QTemporaryDir dir, downloads;
        const QString efi = makeEfi(dir.path());
        QCOMPARE(OpenCore::resolveEfi(dir.path()), efi);
        // A kext that needs Lilu, with a plug-in, goes right after Lilu: before AppleALC.
        makeKext(downloads.path(), "NewGfx.kext", "com.example.NewGfx", {"as.vit9696.Lilu"});
        makeKext(downloads.path() + "/NewGfx.kext/Contents/PlugIns", "NewGfxHelper.kext", "com.example.NewGfxHelper", {"com.example.NewGfx"});
        QString error;
        QVERIFY2(OpenCore::addKext(efi, downloads.filePath("NewGfx.kext"), &error), qPrintable(error));
        QCOMPARE(bundles(efi), (QStringList{"Lilu.kext", "NewGfx.kext", "NewGfx.kext/Contents/PlugIns/NewGfxHelper.kext", "AppleALC.kext"}));
        QVERIFY(QFile::exists(efi + "/OC/Kexts/NewGfx.kext/Contents/Info.plist"));
        QCOMPARE(OpenCore::backups(efi).size(), 1);
        // Adding it again doesn't list it twice.
        QVERIFY(OpenCore::addKext(efi, downloads.filePath("NewGfx.kext"), &error));
        QCOMPARE(bundles(efi).size(), 4);
        QVERIFY(OpenCore::diagnose(efi).size() == 1);  // only the missing SSDT-EC.aml
        // Everything else in config.plist survives, data included.
        const QVariantMap config = OpenCore::readConfig(efi, &error);
        QCOMPARE(config.value("PlatformInfo").toMap().value("Generic").toMap().value("ROM").toByteArray(),
                 QByteArray("\x11\x22\x33\x44\x55\x66", 6));
        QVERIFY(!OpenCore::addKext(efi, downloads.path(), &error));
    }

    void kextsCanBeToggledMovedAndRemoved() {
        QTemporaryDir dir;
        const QString efi = makeEfi(dir.path());
        QString error;
        QVERIFY(OpenCore::setKextEnabled(efi, 1, false, &error));
        QVERIFY(!OpenCore::kexts(efi, &error).at(1).toMap().value("enabled").toBool());
        QVERIFY(OpenCore::moveKext(efi, 1, -1, &error));
        QCOMPARE(bundles(efi), (QStringList{"AppleALC.kext", "Lilu.kext"}));
        QVERIFY(OpenCore::removeKext(efi, 0, &error));
        QCOMPARE(bundles(efi), QStringList{"Lilu.kext"});
        QVERIFY(!QFile::exists(efi + "/OC/Kexts/AppleALC.kext"));
        QCOMPARE(QDir(efi + "/OC/Kexts-removed").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
        QVERIFY(OpenCore::setBootArgs(efi, "  -v   alcid=101 ", &error));
        QCOMPARE(OpenCore::bootArgs(efi), QString("-v alcid=101"));
        QCOMPARE(OpenCore::productName(efi), QString("MacBookPro16,3"));
        // Restoring the first backup brings both kexts back.
        const QStringList backups = OpenCore::backups(efi);
        QVERIFY(backups.size() >= 4);
        QVERIFY(OpenCore::restoreBackup(efi, backups.last(), &error));
        QCOMPARE(bundles(efi), (QStringList{"Lilu.kext", "AppleALC.kext"}));
        QVERIFY(!OpenCore::restoreBackup(efi, "../../etc/passwd", &error));
        // A kext on disk that isn't listed, and one listed that's gone.
        const QVariantList problems = OpenCore::diagnose(efi);
        QStringList kinds;
        for (const QVariant &problem : problems)
            kinds << problem.toMap().value("kind").toString();
        QVERIFY(kinds.contains("missing-kext"));
        QVERIFY(kinds.contains("missing-acpi"));
    }

    void localInstallerSelection() {
        QTemporaryDir dir;
        QByteArray image(4096, 0);
        image[510] = 0x55;
        image[511] = char(0xaa);
        QVERIFY(write(dir.filePath("ubuntu-24.04.img"), image));
        QVERIFY(write(dir.filePath("Win11.iso"), image));
        QVERIFY(write(dir.filePath("incomplete.iso"), "small"));
        const auto linuxList = ImageInfo::localInstallers("Linux", dir.path());
        QCOMPARE(linuxList.size(), 1);
        QCOMPARE(linuxList.first().toMap().value("name").toString(), "ubuntu-24.04.img");
        QCOMPARE(ImageInfo::localInstallers("Windows", dir.path()).size(), 1);
        Backend backend(nullptr, false);
        backend.selectInstaller("Windows", dir.filePath("Win11.iso"));
        QVERIFY(backend.windowsMode());
        backend.selectInstaller("Linux", {});
        QVERIFY(!backend.windowsMode());
        QVERIFY(backend.image().isEmpty());
    }

    void fullEfiRoundTrip() {
        QTemporaryDir dir;
        const QString efi = makeEfi(dir.path());
        QVERIFY(write(efi + "/OC/OpenCore.efi", "loader"));
        QVERIFY(write(efi + "/.hidden", "hidden"));
        QVERIFY(QDir().mkpath(efi + "/Microsoft/Boot"));
        QVERIFY(write(efi + "/Microsoft/Boot/bootmgfw.efi", "windows"));
        QTemporaryDir backups;
        QVERIFY(!EfiSnapshot::save(efi, efi + "/OC").error.isEmpty());
        const auto saved = EfiSnapshot::save(efi, backups.path());
        QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        QVERIFY(write(efi + "/after.txt", "new"));
        const auto restored = EfiSnapshot::restore(saved.path, efi);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QVERIFY(QFileInfo::exists(restored.path + "/after.txt"));
        QVERIFY(!QFileInfo::exists(efi + "/after.txt"));
        QVERIFY(QFileInfo::exists(efi + "/.hidden"));
        QVERIFY(QFileInfo::exists(efi + "/Microsoft/Boot/bootmgfw.efi"));
        QCOMPARE(OpenCore::kexts(efi, nullptr).size(), 2);
        QVERIFY(write(saved.path + "/EFI/OC/OpenCore.efi", "tampered"));
        QVERIFY(!EfiSnapshot::restore(saved.path, efi).error.isEmpty());
        QFile loader(efi + "/OC/OpenCore.efi");
        QVERIFY(loader.open(QIODevice::ReadOnly));
        QCOMPARE(loader.readAll(), QByteArray("loader"));
        QVERIFY(QFile::link(efi + "/OC/OpenCore.efi", efi + "/alias"));
        QVERIFY(!EfiSnapshot::save(efi, backups.path()).error.isEmpty());
    }

    void efiManagerReportsInPlainWords() {
        QTemporaryDir dir;
        makeEfi(dir.path());
        EfiManager manager;
        QVERIFY(!manager.open(dir.path() + "/nothing"));
        QVERIFY(manager.messageIsError());
        QVERIFY(manager.open(dir.path()));
        QCOMPARE(manager.kexts().size(), 2);
        QCOMPARE(manager.product(), QString("MacBookPro16,3"));
        QCOMPARE(manager.problems().size(), 1);
        QVERIFY(manager.problems().first().toMap().value("text").toString().contains("SSDT-EC.aml"));
    }

    void backendFollowsTheHelper() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("image.img"), QByteArray(4096, 'x')));
        Backend backend(nullptr, false);
        backend.applyLsblk(machine);
        backend.setImagePath(dir.filePath("image.img"));
        backend.setLauncher({fakeHelper(dir.path(), "STAGE write\\nPROGRESS 50 100\\nSTAGE verify\\nDONE\\n", 0)});
        backend.writeImage(true);
        QVERIFY(backend.busy());
        QTRY_VERIFY(!backend.busy());
        QCOMPARE(backend.outcome(), int(Backend::Succeeded));
        QFile args(dir.filePath("args"));
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QString line = QString::fromUtf8(args.readAll());
        QVERIFY(line.contains("--helper write --image"));
        QVERIFY(line.contains("--device /dev/sdb --verify"));

        backend.setLauncher({fakeHelper(dir.path(), "STAGE write\\nERROR The drive is full\\n", 1)});
        backend.formatDrive("gpt", "exfat", "DATA");
        QTRY_VERIFY(!backend.busy());
        QCOMPARE(backend.outcome(), int(Backend::Failed));
        QCOMPARE(backend.detail(), QString("The drive is full"));

        // pkexec's own exit code when the password dialog is dismissed.
        backend.setLauncher({fakeHelper(dir.path(), "", 126)});
        backend.formatDrive("gpt", "exfat", "DATA");
        QTRY_VERIFY(!backend.busy());
        QCOMPARE(backend.outcome(), int(Backend::Failed));
        QVERIFY(backend.detail().contains("Authorization"));
    }

    void hackintoshMatcherReadsThisIdeaPad() {
        // The IdeaPad this project targets, as a scan would report it.
        const QVariantMap scan{
            {"machine", QVariantMap{{"type", "laptop"}, {"product", "82MF"}}},
            {"cpu", QVariantMap{{"vendor", "amd"}, {"family", 23}, {"model", 96}, {"name", "AMD Ryzen 7 5700U"}}},
            {"gpus", QVariantList{QVariantMap{{"vendor", "1002"}, {"device", "164c"}, {"id", "1002:164c"}, {"name", "Lucienne"}}}},
            {"wifi", QVariantList{QVariantMap{{"vendor", "10ec"}, {"device", "c822"}, {"id", "10ec:c822"}, {"name", "RTL8822CE"}}}},
            {"ethernet", QVariantList{}},
            {"bluetooth", QVariantList{}},
            {"audio", QVariantList{QVariantMap{{"codec", "ALC257"}, {"full", "Realtek ALC257"}, {"vendor", "10ec"}, {"id", "10ec0257"}}}},
        };
        const QVariantMap db = HackMatch::database();
        QVERIFY2(!db.isEmpty(), "hackdb.json is embedded");
        const QVariantMap report = HackMatch::evaluate(scan, db);
        // AMD Vega iGPU: NootedRed, which the app never fetches.
        QStringList messages;
        bool nootedRedIsManual = false;
        for (const QVariant &kext : report.value("kexts").toList())
            if (kext.toMap().value("name") == "NootedRed")
                nootedRedIsManual = kext.toMap().value("manual").toBool();
        QVERIFY(nootedRedIsManual);
        QStringList blockerText;
        for (const QVariant &b : report.value("blockers").toList())
            blockerText << b.toMap().value("pt").toString() + b.toMap().value("en").toString() + b.toMap().value("both").toString();
        // The Realtek Wi-Fi and the NootedRed cautions are both raised.
        QVERIFY(blockerText.join(' ').contains("Realtek"));
        QVERIFY(blockerText.join(' ').contains("NootedRed"));
        QCOMPARE(report.value("smbios").toString(), QString("MacBookPro16,3"));
        // AMD kernel patch kexts are included, USBToolBox too.
        QStringList kextNames;
        for (const QVariant &kext : report.value("kexts").toList())
            kextNames << kext.toMap().value("name").toString();
        QVERIFY(kextNames.contains("Lilu"));
        QVERIFY(kextNames.contains("AmdTscSync"));
        QVERIFY(kextNames.contains("USBToolBox"));
        QVERIFY(kextNames.contains("AppleALC"));
        // A laptop with a working iGPU path is not called unsupported.
        QVERIFY(report.value("verdict").toString() != "unsupported");
        // NootedRed tops out at Sequoia, so the ceiling is Sequoia, not Tahoe.
        QCOMPARE(report.value("maxMacos").toMap().value("id").toString(), QString("sequoia"));
    }

    void efibuildSetsTheAmdCoreCount() {
        // The algrey core-count patch leaves byte 1 of Replace at zero.
        const QVariantList raw{
            QVariantMap{{"Comment", "algrey | Force cpuid_cores_per_package | 13.3+"},
                        {"Replace", QByteArray::fromHex("ba00000000")},
                        {"Find", QByteArray::fromHex("c1e81a0000")}},
            QVariantMap{{"Comment", "some other patch"},
                        {"Replace", QByteArray::fromHex("9090909090")}}};
        const QVariantList out = EfiBuild::amdCorePatches(raw, 8);
        QCOMPARE(out.at(0).toMap().value("Replace").toByteArray().at(1), char(8));
        QVERIFY(out.at(0).toMap().value("Enabled").toBool());
        // An unrelated patch keeps its bytes.
        QCOMPARE(out.at(1).toMap().value("Replace").toByteArray(), QByteArray::fromHex("9090909090"));
    }

    void efibuildAssemblesAValidConfig() {
        // A minimal stand-in for OpenCore's Sample.plist structure.
        // Like OpenCore's Sample.plist, the Quirks dicts list every valid key
        // up front (here the ones the test checks), so the builder can fill them.
        const QVariantMap sample{
            {"ACPI", QVariantMap{{"Add", QVariantList{}}}},
            {"Booter", QVariantMap{{"Quirks", QVariantMap{{"RebuildAppleMemoryMap", false}}}}},
            {"Kernel", QVariantMap{{"Add", QVariantList{}}, {"Patch", QVariantList{}},
                                   {"Quirks", QVariantMap{{"ProvideCurrentCpuInfo", false},
                                                          {"DisableIoMapper", false}}}}},
            {"Misc", QVariantMap{{"Boot", QVariantMap{}}, {"Debug", QVariantMap{}}, {"Security", QVariantMap{}}}},
            {"NVRAM", QVariantMap{{"Add", QVariantMap{{"7C436110-AB2A-4BBB-A880-FE41995C9F82", QVariantMap{}}}}}},
            {"PlatformInfo", QVariantMap{{"Generic", QVariantMap{}}}},
            {"UEFI", QVariantMap{{"Drivers", QVariantList{}}, {"Quirks", QVariantMap{}}}}};
        const QVariantMap db = HackMatch::database();
        const QVariantList kextAdd{QVariantMap{{"BundlePath", "Lilu.kext"}, {"Enabled", true}}};
        const QVariantMap config = EfiBuild::assembleConfig(
            sample, db.value("quirks").toMap(), "amd-zen-laptop",
            "-v keepsyms=1 debug=0x100 alcid=11", "MacBookPro16,3", kextAdd,
            {"SSDT-EC-USBX.aml"}, {"OpenRuntime.efi", "HfsPlus.efi"},
            {}, "C02ABC", "C02XYZ", "1234-UUID", QByteArray::fromHex("001122334455"));

        // The identity landed.
        const QVariantMap generic = config.value("PlatformInfo").toMap().value("Generic").toMap();
        QCOMPARE(generic.value("SystemProductName").toString(), QString("MacBookPro16,3"));
        QCOMPARE(generic.value("SystemSerialNumber").toString(), QString("C02ABC"));
        QCOMPARE(generic.value("ROM").toByteArray(), QByteArray::fromHex("001122334455"));
        // Boot args and the quirks reached the right places.
        const QVariantMap boot = config.value("NVRAM").toMap().value("Add").toMap()
                                     .value("7C436110-AB2A-4BBB-A880-FE41995C9F82").toMap();
        QVERIFY(boot.value("boot-args").toString().contains("alcid=11"));
        QVERIFY(config.value("Kernel").toMap().value("Quirks").toMap().value("ProvideCurrentCpuInfo").toBool());
        QVERIFY(config.value("Booter").toMap().value("Quirks").toMap().value("RebuildAppleMemoryMap").toBool());
        // The advisory "true if VT-d…" string was NOT written as DisableIoMapper.
        QVERIFY(config.value("Kernel").toMap().value("Quirks").toMap()
                    .value("DisableIoMapper").typeId() != QMetaType::QString);
        // Kexts, drivers and ACPI are listed.
        QCOMPARE(config.value("Kernel").toMap().value("Add").toList().size(), 1);
        QCOMPARE(config.value("UEFI").toMap().value("Drivers").toList().size(), 2);
        QCOMPARE(config.value("ACPI").toMap().value("Add").toList().first().toMap().value("Path").toString(),
                 QString("SSDT-EC-USBX.aml"));
        // And the whole thing round-trips through the plist serializer.
        QString error;
        const QByteArray xml = Plist::serialize(config);
        QVERIFY2(!Plist::parse(xml, &error).toMap().isEmpty(), qPrintable(error));
    }

    void unlockStripsOfficeProtection() {
        if (!PasswordTools::canUnlock())
            QSKIP("zip/unzip not installed");
        QTemporaryDir dir;
        const QString src = dir.path() + "/src";
        QVERIFY(QDir().mkpath(src + "/xl/worksheets"));
        QVERIFY(write(src + "/[Content_Types].xml",
                      "<?xml version=\"1.0\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                      "<Default Extension=\"xml\" ContentType=\"application/xml\"/></Types>"));
        QVERIFY(write(src + "/xl/workbook.xml",
                      "<?xml version=\"1.0\"?><workbook><workbookProtection workbookPassword=\"CC3B\" lockStructure=\"1\"/>"
                      "<sheets/></workbook>"));
        QVERIFY(write(src + "/xl/worksheets/sheet1.xml",
                      "<?xml version=\"1.0\"?><worksheet><sheetData/>"
                      "<sheetProtection sheet=\"1\" password=\"CC3B\"/></worksheet>"));
        const QString xlsx = dir.path() + "/book.xlsx";
        QProcess zip;
        zip.setWorkingDirectory(src);
        zip.start("zip", {"-r", "-X", "-q", xlsx, "."});
        QVERIFY(zip.waitForFinished(30000));
        QVERIFY(QFileInfo::exists(xlsx));

        // Detected as removable, naming the two locks.
        const PasswordTools::Protection found = PasswordTools::detectProtection(xlsx);
        QVERIFY(found.removable);
        QVERIFY(found.what.join(' ').contains("sheet", Qt::CaseInsensitive));
        QVERIFY(found.what.join(' ').contains("workbook", Qt::CaseInsensitive));

        // Unlocked copy opens as a zip with the protection tags gone.
        const QString out = dir.path() + "/book-unlocked.xlsx";
        std::atomic_bool cancel{false};
        const PasswordTools::Outcome result = PasswordTools::unlock(xlsx, out, cancel, {});
        QVERIFY2(result.ok, qPrintable(result.error));
        QProcess show;
        show.start("unzip", {"-p", out, "xl/worksheets/sheet1.xml"});
        QVERIFY(show.waitForFinished(15000));
        QVERIFY(!show.readAllStandardOutput().contains("sheetProtection"));
        // And the file that had no protection is reported as such.
        const QString plainOut = dir.path() + "/plain.docx";
        QVERIFY(write(dir.path() + "/plain.txt", "x"));
        QCOMPARE(PasswordTools::detectProtection(dir.path() + "/plain.txt").removable, false);
    }

    void hardwareScanReadsRealParts() {
        // On the machine running the tests: at least a CPU with a vendor.
        const QVariantMap scan = HwScan::scan();
        QVERIFY(scan.contains("cpu"));
        const QString vendor = scan.value("cpu").toMap().value("vendor").toString();
        QVERIFY(vendor == "intel" || vendor == "amd" || vendor == "other");
        // And it feeds the matcher without crashing.
        const QVariantMap report = HackMatch::evaluate(scan, HackMatch::database());
        QVERIFY(report.contains("verdict"));
        qInfo() << "this machine →" << report.value("verdict").toString()
                << report.value("smbios").toString()
                << report.value("maxMacos").toMap().value("name").toString();
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void reportFormats() {
        QTemporaryDir dir;
        QVariantList rows{QVariantMap{{"name","CPU"}, {"body", QString("áudio <script> & GPU\n").repeated(175)}}};
        for (const QString &ext : QStringList{"pdf","md","txt","htm"}) {
            QFile f(dir.filePath("report."+ext));
            QVERIFY(HardwareReport::writeReport(f.fileName(),ext,rows));
            QVERIFY(f.open(QIODevice::ReadOnly));
            const auto data = f.readAll();
            if (ext == "pdf") QVERIFY(data.startsWith("%PDF") && data.contains("%%EOF"));
            else if (ext == "htm") QVERIFY(data.count("&lt;script&gt;") == 175 && !data.contains("<script>"));
            else QCOMPARE(data.count("áudio"),175);
        }
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(nullptr, false);
        backend.applyLsblk(machine);
        EfiManager efi;
        Updater updater("1.0.0");
        AiAssistant ai;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        PortalFilePicker picker;
        HardwareReport report(&picker);
        engine.rootContext()->setContextProperty("hardwareReport", &report);
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("efi", &efi);
        engine.rootContext()->setContextProperty("updater", &updater);
        engine.rootContext()->setContextProperty("ai", &ai);
        engine.rootContext()->setContextProperty("appVersion", QString("1.0.0"));
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Every page opens from the keyboard, and the format page asks before erasing.
        auto *title = item(window->contentItem(), "pageTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("Write image"));
        auto *list = item(window->contentItem(), "osDistribution");
        QVERIFY(list && list->property("count").toInt() >= 12);
        window->setProperty("page", 3);
        auto *chip = item(window->contentItem(), "efiPartitionIcon");
        QVERIFY(chip);
        for (int width : {820, 1908}) {
            window->resize(width, 800);
            QTRY_VERIFY(chip->width() == 22 && chip->height() == 22);
        }
        window->setProperty("page", 11);
        QCOMPARE(title->property("text").toString(), QString("Hardware"));
        window->setProperty("page", 0);
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(title->property("text").toString(), QString("Format"));
        auto *confirm = window->findChild<QObject *>("confirmErase");
        QVERIFY(confirm);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QVERIFY(!backend.busy());
        for (int key : {Qt::Key_3, Qt::Key_4, Qt::Key_5, Qt::Key_1})
            QTest::keyClick(window, key);
        QCOMPARE(title->property("text").toString(), QString("Write image"));

        auto *support = window->findChild<QObject *>("support");
        QVERIFY(support);
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(support->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!support->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(GCPUSBTOOLSTests)
#include "gcp-usb-tools_tests.moc"
