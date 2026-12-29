#include "hardwarereport.h"
#include <QTemporaryDir>
#include <QTest>

class Picker final : public FilePicker {
public:
    QTemporaryDir dir;
    QString file;
    void pick(const Request &r) override {
        file = dir.filePath(r.suggestedName);
        emit picked(r.purpose, QUrl::fromLocalFile(file));
    }
};

class HardwareTests final : public QObject {
    Q_OBJECT
private slots:
    void scanAndExport() {
        Picker p;
        QVERIFY(p.dir.isValid());
        HardwareReport report(&p);
        report.scan();
        QTRY_VERIFY_WITH_TIMEOUT(!report.busy(), 240000);
        QVERIFY(report.sections().size() >= 9);
        for (int i : {0, 1, 2})
            QVERIFY(report.sections()[i].toMap()["body"].toString().size() > 30);
        for (const QString &ext : QStringList{"pdf","md","txt","htm"}) {
            report.save(ext);
            QVERIFY(p.file.endsWith("." + ext));
            QVERIFY(QFileInfo(p.file).size() > 1000);
        }
    }
};
QTEST_MAIN(HardwareTests)
#include "hardware_tests.moc"
