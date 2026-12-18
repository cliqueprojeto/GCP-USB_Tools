#pragma once

#include <QList>
#include <QStringList>
#include <QVariantMap>
#include <functional>

namespace MacStorage {
struct Disk {
    QString id;
    QString name;
    qint64 size;
    QStringList volumes;
};
struct Result {
    QByteArray output;
    QString error;
};
using Command = std::function<Result(const QString &, const QStringList &)>;
Result execute(const QString &program, const QStringList &arguments);
QList<Disk> externalDisks(QString &error, const Command &run = execute);
QString eject(const Disk &disk, const Command &run = execute);
QString mountImage(const QString &path, QStringList &folders, const Command &run = execute);
QString sha256(const QString &path, QString &error);
}
