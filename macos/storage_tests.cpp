#include "storage.h"
#include "plist.h"
#include <QtTest>
#include <QStorageInfo>

using namespace DesktopStorage;

class StorageTests : public QObject {
    Q_OBJECT
private slots:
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
                       {"Internal", args.last() == "disk0"}, {"Whole", true}, {"TotalSize", 1000}};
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
        const auto detached = execute("/usr/bin/hdiutil", {"detach", volumes.first()});
        QVERIFY2(detached.error.isEmpty(), qPrintable(detached.error));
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
