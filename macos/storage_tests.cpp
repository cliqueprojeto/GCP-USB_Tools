#include "operations.h"
#include "plist.h"
#include <QtTest>
#include <QStorageInfo>

using namespace DesktopStorage;

class StorageTests : public QObject {
    Q_OBJECT
private slots:
    void cruzerBladeFormat() {
        Job job{"format", Disk{"disk6", "Cruzer Blade", 31300000000LL, {}, "registry6"}, {}, "BACKUP", "exFAT", "GPT"};
        QStringList erase;
        int calls = 0;
        QString startup = "disk1s1";
        bool timeout = false;
        Command run = [&](const QString &, const QStringList &args) -> Result {
            QVariantMap map;
            if (args.last() == "/")
                map = {{"DeviceIdentifier", startup}};
            else if (args.first() == "list")
                map = {{"AllDisksAndPartitions", QVariantList{QVariantMap{{"DeviceIdentifier", "disk5"}},
                                                              QVariantMap{{"DeviceIdentifier", "disk6"}}}}};
            else if (args.first() == "eraseDisk") {
                ++calls;
                erase = args;
                return {};
            } else if (args.last() == "disk6" && !timeout)
                map = {{"DeviceIdentifier", "disk6"}, {"MediaName", "Cruzer Blade"},
                       {"TotalSize", 31300000000LL}, {"VirtualOrPhysical", "Physical"},
                       {"WholeDisk", true}, {"Internal", false}};
            else
                return {{}, "timeout"};
            return {Plist::serialize(map), {}};
        };
        auto identity = [](const QString &) { return QString("registry6"); };
        std::atomic_bool cancelled{false};
        QVERIFY(formatSelectedMac(job, cancelled, run, identity).isEmpty());
        QCOMPARE(erase, QStringList({"eraseDisk", "ExFAT", "BACKUP", "GPT", "/dev/disk6"}));
        cancelled = true;
        QCOMPARE(formatSelectedMac(job, cancelled, run, identity), "cancelled");
        cancelled = false;
        int checks = 0;
        QVERIFY(!formatSelectedMac(job, cancelled, run, [&](const QString &) {
            return ++checks == 1 ? QString("registry6") : QString("swapped");
        }).isEmpty());
        timeout = true;
        QVERIFY(formatSelectedMac(job, cancelled, run, identity).contains("timeout"));
        timeout = false;
        startup = "disk6s2";
        QVERIFY(!formatSelectedMac(job, cancelled, run, identity).isEmpty());
        QCOMPARE(calls, 1);
    }

    void systemEfiWithoutExternalScan() {
        Job job{"efi-system", {}, {}, "/dev/disk1s1"};
        QStringList prompts;
        const Command run = [&](const QString &tool, const QStringList &args) -> Result {
            if (tool == "/usr/bin/osascript") {
                prompts << args.last();
                return {};
            }
            QVariantMap map;
            if (args.last() == "/")
                map = {{"DeviceIdentifier", "disk3s1s1"}, {"FilesystemType", "apfs"},
                       {"APFSPhysicalStores", QVariantList{QVariantMap{{"APFSPhysicalStore", "disk1s2"}}}}};
            else if (args == QStringList{"list", "-plist", "disk1"}) {
                const QVariantList parts{QVariantMap{{"DeviceIdentifier", "disk1s1"}, {"Content", "EFI"}}};
                map = {{"AllDisksAndPartitions", QVariantList{QVariantMap{{"Partitions", parts}}}}};
            } else
                return {{}, "unexpected command"};
            return {Plist::serialize(map), {}};
        };
        std::atomic_bool cancelled{false};
        QVERIFY(efiInUserSession(job, cancelled, run).isEmpty());
        QCOMPARE(prompts.first(), "do shell script \"/usr/sbin/diskutil mount /dev/disk1s1\" with administrator privileges");
        job.file = "/dev/disk1s2";
        QVERIFY(!efiInUserSession(job, cancelled, run).isEmpty());
        job.file = "/dev/disk1s1; echo";
        QVERIFY(!efiInUserSession(job, cancelled, run).isEmpty());
        QCOMPARE(prompts.size(), 1);
    }

    void formatArguments() {
        Job job{"format", Disk{"disk7"}, {}, "Meu USB", "FAT32", "MBR"};
        QCOMPARE(macEraseArguments(job), QStringList({"eraseDisk", "MS-DOS FAT32", "MEU USB", "MBR", "/dev/disk7"}));
        job.options = "GPT";
        job.format = "exFAT";
        QCOMPARE(macEraseArguments(job).at(1), "ExFAT");
        job.file = "bad/name";
        QVERIFY(macEraseArguments(job).isEmpty());
        job.file.clear();
        job.disk.id = "disk7s1";
        QVERIFY(macEraseArguments(job).isEmpty());
    }
    void exactEfiOnly() {
        QStringList called;
        Command run = [&](const QString &, const QStringList &args) -> Result {
            if (args.first() != "list") {
                called = args;
                return {};
            }
            QVariantList parts;
            for (auto id : {"disk7s1", "disk7s3", "disk8s1"})
                parts << QVariantMap{{"DeviceIdentifier", id}, {"Content", "EFI"}};
            QVariantList disks{QVariantMap{{"Partitions", parts}}};
            return {Plist::serialize(QVariantMap{{"AllDisksAndPartitions", disks}}), {}};
        };
        Disk d{"disk7"};
        QVERIFY(!changeMacEfi(d, "/dev/disk8s1", true, run).isEmpty());
        QVERIFY(called.isEmpty());
        QVERIFY(changeMacEfi(d, "/dev/disk7s3", true, run).isEmpty());
        QCOMPARE(called, QStringList({"mount", "disk7s3"}));
        QVERIFY(changeMacEfi(d, "/dev/disk7s3", false, run).isEmpty());
        QCOMPARE(called, QStringList({"unmount", "disk7s3"}));
    }
    void startupAndInternalDisksExcluded() {
        bool ejected = false;
        Command run = [&](const QString &, const QStringList &args) -> Result {
            QVariantMap map;
            if (args.last() == "/") {
                map = {{"DeviceIdentifier", "disk3s1s1"}, {"FilesystemType", "apfs"},
                       {"APFSPhysicalStores", QVariantList{QVariantMap{{"APFSPhysicalStore", "disk2s2"}}}}};
            } else if (args.first() == "list") {
                QVariantList rows;
                for (auto id : {"disk0", "disk2", "disk3", "disk4", "disk4s1"})
                    rows << QVariantMap{{"DeviceIdentifier", id}};
                map.insert("AllDisksAndPartitions", rows);
            } else if (args.first() == "eject") {
                ejected = true;
                return {};
            } else {
                map = {{"DeviceIdentifier", args.last()}, {"VirtualOrPhysical", "Physical"},
                       {"Internal", args.last() == "disk0"}, {"WholeDisk", true}, {"TotalSize", 1000}};
            }
            return {Plist::serialize(map), {}};
        };
        QString error;
        const auto disks = externalDisks(error, run);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(disks.size(), 1);
        QCOMPARE(disks.first().id, "disk4");
        QVERIFY(!eject({"disk2", {}, 1000, {}}, run).isEmpty());
        QVERIFY(!eject({"disk4", {}, 2000, {}}, run).isEmpty());
        QVERIFY(!ejected);
        QVERIFY(eject(disks.first(), run).isEmpty());
        QVERIFY(ejected);
    }
    void unknownStartupDisk() {
        QString error;
        const auto disks = externalDisks(error, [](const QString &, const QStringList &) -> Result {
            return {Plist::serialize(QVariantMap{{"DeviceIdentifier", "disk3s1s1"},
                                                {"FilesystemType", "apfs"}}), {}};
        });
        QVERIFY(disks.isEmpty());
        QVERIFY(!error.isEmpty());
    }
    void readOnlyImage() {
        QStringList folders;
        QStringList command;
        const QString error = mountImage("/tmp/Test image.dmg", folders,
            [&](const QString &tool, const QStringList &args) -> Result {
                command = QStringList{tool} + args;
                const QVariantList entities{QVariantMap{{"mount-point", "/Volumes/Test image"}}};
                return {Plist::serialize(QVariantMap{{"system-entities", entities}}), {}};
            });
        QVERIFY(error.isEmpty());
        QCOMPARE(command, QStringList({"/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse",
                                       "-plist", "/tmp/Test image.dmg"}));
        QCOMPARE(folders, QStringList{"/Volumes/Test image"});
    }
#ifdef Q_OS_MACOS
    void nativeDiskInventory() {
        QString error;
        externalDisks(error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
    void nativeImage() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("test.dmg");
        const auto created = execute("/usr/bin/hdiutil", {"create", "-size", "16m", "-fs", "HFS+",
                                                         "-volname", "GCP-Test", path});
        QVERIFY2(created.error.isEmpty(), qPrintable(created.error));
        QStringList volumes;
        const auto error = mountImage(path, volumes);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const bool readOnly = QStorageInfo(volumes.first()).isReadOnly();
        const auto detached = unmountImage(path);
        QVERIFY2(detached.isEmpty(), qPrintable(detached));
        QVERIFY(readOnly);
    }
#endif
    void checksum() {
        QTemporaryFile file;
        QVERIFY(file.open());
        QCOMPARE(file.write("abc"), 3);
        file.close();
        QString error;
        QCOMPARE(sha256(file.fileName(), error),
                 QString("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QVERIFY(error.isEmpty());
    }
};
QTEST_GUILESS_MAIN(StorageTests)
#include "storage_tests.moc"
