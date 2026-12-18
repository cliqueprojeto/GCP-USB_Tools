#pragma once
#include "storage.h"
#include <QIODevice>

namespace DesktopStorage {
struct Job {
    QString action;
    Disk disk;
    Disk source;
    QString file;
    QString format;
};
QString validate(const Job &job, const QList<Disk> &inventory);
QString runAuthorized(const Job &job);
int helper(const QString &encoded);
QString copyVerified(QIODevice &input, QIODevice &output, qint64 bytes,
                     QIODevice *badRanges = nullptr);
QString hardwareReport();
QString formatExternal(const Disk &disk, const QString &format);
QString mountEfi(const Disk &disk);
QString prepareDisk(const Disk &disk);
QString nativePath(const Disk &disk);
Result runLong(const QString &program, const QStringList &args);
}
