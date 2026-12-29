#pragma once

#include <QList>
#include <QStringList>
#include <QVariantMap>
#include <functional>

namespace DesktopStorage {
struct Disk {
    QString id;
    QString name;
    qint64 size = 0;
    QStringList volumes;
    QString uniqueId = {};
};
struct Result {
    QByteArray output;
    QString error;
};
using Command = std::function<Result(const QString &, const QStringList &)>;
Result executeTimed(const QString &program, const QStringList &arguments, int timeoutMs);
Result execute(const QString &program, const QStringList &arguments);
QList<Disk> externalDisks(QString &error, const Command &run = execute);
QString eject(const Disk &disk, const Command &run = execute);
QString mountImage(const QString &path, QStringList &folders, const Command &run = execute);
QString unmountImage(const QString &path, const Command &run = execute);
QString sha256(const QString &path, QString &error);
}
