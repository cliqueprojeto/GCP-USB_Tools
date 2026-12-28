#include "operations.h"
#include <QtTest>

using namespace DesktopStorage;
class WindowsTests : public QObject {
    Q_OBJECT
private slots:
    void formatAndEfiSelection() {
        QString script;
        const Command run = [&](const QString &, const QStringList &args) -> Result {
            script = args.last();
            return {};
        };
        Job job{"format", Disk{"6", "Cruzer Blade", 31300000000LL, {}, "uid"}, {}, "BACKUP", "exFAT", "GPT"};
        QVERIFY(formatWindows(job, run).isEmpty());
        QVERIFY(script.contains("-PartitionStyle GPT") && script.contains("-NewFileSystemLabel 'BACKUP'"));
        job.options = "MBR";
        job.format = "NTFS";
        QVERIFY(formatWindows(job, run).isEmpty());
        QVERIFY(script.contains("-PartitionStyle MBR") && script.contains("-FileSystem NTFS"));
        script.clear();
        job.file = "bad'name";
        QVERIFY(!formatWindows(job, run).isEmpty());
        QVERIFY(script.isEmpty());
        job.action = "efi-unmount";
        job.file = "Disco 5 partição 2";
        QVERIFY(!changeWindowsEfi(job, run).isEmpty());
        QVERIFY(script.isEmpty());
        job.file = "Disco 6 partição 2";
        QVERIFY(changeWindowsEfi(job, run).isEmpty());
        QVERIFY(script.contains("-PartitionNumber 2") && script.contains("Remove-PartitionAccessPath"));
        job.action = "efi-system";
        QVERIFY(changeWindowsEfi(job, run).isEmpty());
        QVERIFY(script.contains("IsSystem") && !script.contains("Clear-Disk"));
    }
    void inventory() {
        QString error;
        const auto disks = externalDisks(error, [](const QString &, const QStringList &) -> Result {
            return {R"([{"number":1,"name":"USB","size":123456,"volumes":["E","X;"],"uid":"123"}])", {}};
        });
        QVERIFY(error.isEmpty());
        QCOMPARE(disks.size(), 1);
        QCOMPARE(disks.first().volumes, QStringList{"E:/"});
    }
    void image() {
        QStringList folders;
        QString script;
        auto run = [&](const QString &, const QStringList &args) -> Result {
            script = args.last();
            return {"E\r\n", {}};
        };
        QVERIFY(!mountImage("unknown.dmg", folders, run).isEmpty());
        QVERIFY(script.isEmpty());
        QVERIFY(mountImage("C:/a'b.iso", folders, run).isEmpty());
        QVERIFY(script.contains("-Access ReadOnly"));
        QVERIFY(!script.contains("a'b"));
        QCOMPARE(folders, QStringList{"E:/"});
    }
#ifdef Q_OS_WIN
    void nativeInventory() {
        QString error;
        externalDisks(error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }
#endif
};
QTEST_GUILESS_MAIN(WindowsTests)
#include "storage_tests.moc"
