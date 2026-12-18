#include "storage.h"
#include <QtTest>

using namespace DesktopStorage;
class WindowsTests : public QObject {
    Q_OBJECT
private slots:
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
