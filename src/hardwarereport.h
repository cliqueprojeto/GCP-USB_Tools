#pragma once
#include "filepicker.h"
#include <QVariantList>

class HardwareReport : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantList sections READ sections NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit HardwareReport(FilePicker *picker);
    bool busy() const { return running; }
    QVariantList sections() const { return rows; }
    QString status() const { return message; }
    Q_INVOKABLE void scan();
    Q_INVOKABLE void save(const QString &format);
    static bool writeReport(const QString &path, const QString &format, const QVariantList &sections);
signals:
    void changed();
private:
    FilePicker *picker;
    bool running = false;
    QVariantList rows;
    QString message;
};
