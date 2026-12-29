#include "efisnapshot.h"
#include "operations.h"
#include "opencore.h"
#include "plist.h"
#include "updater.h"
#include <QtTest>
using namespace DesktopStorage;

class OperationsTests : public QObject {
    Q_OBJECT
private slots:
    void platformUpdate() {
        QVERIFY(Updater::isNewer("1.1.0-rc.1", "1.1.0"));
        QVERIFY(!Updater::isNewer("1.1.0-rc.1", "1.0.1"));
        const auto release = Updater::parseLatest(R"({"tag_name":"v2.0.0","assets":[
          {"name":"GCP-USB-TOOLS-Windows-x64-Setup.exe","browser_download_url":"win"},
          {"name":"GCP-USB-TOOLS-macOS-arm64.dmg","browser_download_url":"arm"},
          {"name":"GCP-USB-TOOLS-macOS-x86_64.dmg","browser_download_url":"intel"},
          {"name":"gcp-usb-tools-2.0.0-linux-x86_64.tar.gz","browser_download_url":"linux"},
          {"name":"gcp-usb-tools-2.0.0-linux-x86_64.tar.gz.sha256","browser_download_url":"sum"},
          {"name":"GCP-USB-TOOLS-macOS-x86_64.dmg.sha256","browser_download_url":"wrong"}]})");
#ifdef Q_OS_WIN
        QCOMPARE(release.tarUrl, "win");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
        QCOMPARE(release.tarUrl, "arm");
#elif defined(Q_OS_MACOS)
        QCOMPARE(release.tarUrl, "intel");
#else
        QCOMPARE(release.tarUrl, "linux");
        QCOMPARE(release.shaUrl, "sum");
#endif
    }
    void identity() {
        Disk disk{"disk5", "USB", 8192, {}, "first"};
        Disk other{"disk6", "USB", 16384, {}, "second"};
        Job job{"clone", other, disk, {}, {}};
        QVERIFY(validate(job, {disk, other}).isEmpty());
        std::swap(job.disk, job.source);
        QVERIFY(!validate(job, {disk, other}).isEmpty());
        job.source = disk;
        QVERIFY(!validate(job, {disk, other}).isEmpty());
        job.action = "format";
        job.format = "exFAT";
        QVERIFY(validate(job, {disk, other}).isEmpty());
        disk.uniqueId = "replacement";
        QVERIFY(!validate(job, {disk, other}).isEmpty());
    }
    void validatePaths() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Disk target{"disk4", "USB", 4096, {}, "id"};
        Job job{"backup", target, {}, dir.filePath("backup.img"), {}};
        QVERIFY2(validate(job, {target}).isEmpty(), qPrintable(validate(job, {target})));
        QFile image(job.file);
        QVERIFY(image.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QCOMPARE(image.write(QByteArray(4096, 'a')), 4096);
        image.close();
        QVERIFY(!validate(job, {target}).isEmpty());
        job.action = "write";
        QVERIFY(validate(job, {target}).isEmpty());
        target.volumes << dir.path();
        QVERIFY(!validate(job, {target}).isEmpty());
    }
    void copyAndVerify() {
        QTemporaryFile input, output;
        QVERIFY(input.open() && output.open());
        const QByteArray data(1024 * 1024 + 512, 'a');
        QCOMPARE(input.write(data), data.size());
        QVERIFY(input.seek(0));
        QVERIFY(copyVerified(input, output, data.size()).isEmpty());
        QVERIFY(output.seek(0));
        QCOMPARE(output.readAll(), data);
        QVERIFY(!copyVerified(input, output, 512).isEmpty());
    }
    void recovery() {
        QBuffer input, output, log;
        input.setData(QByteArray(4096, 'b'));
        QVERIFY(input.open(QIODevice::ReadOnly));
        QVERIFY(output.open(QIODevice::ReadWrite));
        QVERIFY(log.open(QIODevice::WriteOnly));
        QVERIFY(copyVerified(input, output, 8192, &log).contains("parcial"));
        QCOMPARE(output.data(), input.data() + QByteArray(4096, '\0'));
        QCOMPARE(log.data(), QByteArray("4096,4096\n"));
    }
    void validateNativeActions() {
        Disk disk{"disk7", "USB", 8192, {}, "uid7"};
        const QList<Disk> inv{disk};
        // repair needs only a present external disk.
        QVERIFY(validate(Job{"repair", disk, {}, {}, {}}, inv).isEmpty());
        QVERIFY(!validate(Job{"repair", disk, {}, {}, {}}, {}).isEmpty());
        // scan needs an absolute report path.
        QVERIFY(validate(Job{"scan", disk, {}, "/tmp/scan.txt", {}}, inv).isEmpty());
        QVERIFY(!validate(Job{"scan", disk, {}, "scan.txt", {}}, inv).isEmpty());
        // mac-usb needs an existing EFI directory.
        QTemporaryDir efiDir;
        QVERIFY(efiDir.isValid());
        QVERIFY(validate(Job{"mac-usb", disk, {}, efiDir.path(), {}}, inv).isEmpty());
        QVERIFY(!validate(Job{"mac-usb", disk, {}, efiDir.filePath("missing"), {}}, inv).isEmpty());
        // windows-usb needs a readable .iso that fits the disk.
        QFile iso(efiDir.filePath("win.iso"));
        QVERIFY(iso.open(QIODevice::WriteOnly) && iso.write(QByteArray(4096, 'x')) == 4096);
        iso.close();
        QVERIFY(validate(Job{"windows-usb", disk, {}, iso.fileName(), {}}, inv).isEmpty());
        QVERIFY(!validate(Job{"windows-usb", disk, {}, efiDir.filePath("none.iso"), {}}, inv).isEmpty());
        QVERIFY(!validate(Job{"windows-usb", disk, {}, efiDir.filePath("win.img"), {}}, inv).isEmpty());
        // efi-system is allowed with no external match (mount-only on the boot disk).
        QVERIFY(validate(Job{"efi-system", {}, {}, {}, {}}, {}).isEmpty());
        // Unknown actions are still rejected.
        QVERIFY(!validate(Job{"bogus", disk, {}, {}, {}}, inv).isEmpty());
    }
    void efi() {
        QTemporaryDir temp;
        const auto root = temp.filePath("EFI");
        QVERIFY(QDir().mkpath(root + "/OC"));
        QFile config(root + "/OC/config.plist");
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write(Plist::serialize(QVariantMap{{"Kernel", QVariantMap{}}}));
        config.close();
        QString error;
        QVERIFY(OpenCore::setBootArgs(root, "-v", &error));
        QCOMPARE(OpenCore::bootArgs(root), "-v");
        QVERIFY(OpenCore::restoreBackup(root, OpenCore::backups(root).first(), &error));
        QVERIFY(OpenCore::bootArgs(root).isEmpty());
        QFile loader(root + "/OC/OpenCore.efi");
        QVERIFY(loader.open(QIODevice::WriteOnly));
        loader.write("test");
        loader.close();
        QTemporaryDir dest;
        const auto saved = EfiSnapshot::save(root, dest.path());
        QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
        QVERIFY(OpenCore::setBootArgs(root, "-v", &error));
        const auto restored = EfiSnapshot::restore(saved.path, root);
        QVERIFY2(restored.error.isEmpty(), qPrintable(restored.error));
        QVERIFY(OpenCore::bootArgs(root).isEmpty());
        QCOMPARE(OpenCore::bootArgs(restored.path), "-v");
    }
};
QTEST_GUILESS_MAIN(OperationsTests)
#include "operations_tests.moc"
