#include "imagetools.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>

namespace {

struct Result {
    bool ok = false;
    QByteArray out;
    QString error;
};

Result run(const QString &program, const QStringList &arguments, int timeoutMs = 60000) {
    QProcess process;
    process.start(program, arguments);
    Result result;
    if (!process.waitForStarted()) {
        result.error = QStringLiteral("%1 is not installed").arg(program);
        return result;
    }
    process.waitForFinished(timeoutMs);
    result.out = process.readAllStandardOutput();
    result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (!result.ok)
        result.error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return result;
}

// The loop device and its partitions, with what each holds and where it's mounted.
QJsonArray blockTree(const QString &loop) {
    const Result listed = run("lsblk", {"-J", "-o", "PATH,FSTYPE,MOUNTPOINTS", loop});
    QJsonArray flat;
    std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &devices) {
        for (const QJsonValue &value : devices) {
            const QJsonObject device = value.toObject();
            flat.append(device);
            walk(device.value("children").toArray());
        }
    };
    walk(QJsonDocument::fromJson(listed.out).object().value("blockdevices").toArray());
    return flat;
}

QStringList mountpointsOf(const QJsonObject &device) {
    QStringList found;
    for (const QJsonValue &mount : device.value("mountpoints").toArray())
        if (!mount.toString().isEmpty())
            found << mount.toString();
    return found;
}

} // namespace

QString ImageTools::parseLoopSetup(const QString &output) {
    static const QRegularExpression loop(R"((/dev/loop\d+))");
    return loop.match(output).captured(1);
}

QVariantList ImageTools::parseLosetup(const QByteArray &json) {
    QVariantList loops;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).object().value("loopdevices").toArray()) {
        const QJsonObject loop = value.toObject();
        const QString file = loop.value("back-file").toString().remove(QRegularExpression(R"( \(deleted\)$)"));
        // Snap and other packages keep squashfs loops of their own; only images count.
        if (file.isEmpty() || file.endsWith(".snap") || file.startsWith("/var/lib/"))
            continue;
        loops << QVariantMap{{"loop", loop.value("name").toString()}, {"image", file}};
    }
    return loops;
}

QString ImageTools::mount(const QString &image, QStringList *mountpoints, QString *error) {
    const Result setup = run("udisksctl", {"loop-setup", "--read-only", "--no-user-interaction", "-f", image});
    const QString loop = parseLoopSetup(QString::fromUtf8(setup.out));
    if (loop.isEmpty()) {
        *error = setup.error.isEmpty() ? QStringLiteral("udisks could not attach the image") : setup.error;
        return {};
    }
    // udisks adds the partitions a moment after the loop device itself.
    run("udevadm", {"settle", "--timeout=5"});
    for (const QJsonValue &value : blockTree(loop)) {
        const QJsonObject device = value.toObject();
        const QString fs = device.value("fstype").toString();
        if (fs.isEmpty() || fs == "swap" || fs == "crypto_LUKS")
            continue;
        QStringList already = mountpointsOf(device);
        if (!already.isEmpty()) {
            *mountpoints << already;
            continue;
        }
        const Result mounted = run("udisksctl", {"mount", "--no-user-interaction", "-o", "ro", "-b", device.value("path").toString()});
        const QString at = QString::fromUtf8(mounted.out).section(" at ", 1).trimmed().remove(QRegularExpression("\\.$"));
        if (!at.isEmpty())
            *mountpoints << at;
    }
    if (mountpoints->isEmpty()) {
        unmount(loop);
        *error = QStringLiteral("The image has no file system this computer can open");
        return {};
    }
    return loop;
}

QString ImageTools::unmount(const QString &loop) {
    if (!QRegularExpression(R"(^/dev/loop\d+$)").match(loop).hasMatch())
        return QStringLiteral("%1 is not a loop device").arg(loop);
    for (const QJsonValue &value : blockTree(loop)) {
        const QJsonObject device = value.toObject();
        if (!mountpointsOf(device).isEmpty()) {
            const Result unmounted = run("udisksctl", {"unmount", "--no-user-interaction", "-b", device.value("path").toString()});
            if (!unmounted.ok)
                return unmounted.error;
        }
    }
    const Result deleted = run("udisksctl", {"loop-delete", "--no-user-interaction", "-b", loop});
    return deleted.ok ? QString() : deleted.error;
}

QVariantList ImageTools::attached() {
    QVariantList images;
    for (const QVariant &value : parseLosetup(run("losetup", {"-J", "-l"}).out)) {
        QVariantMap image = value.toMap();
        QStringList mounts;
        for (const QJsonValue &device : blockTree(image.value("loop").toString()))
            mounts << mountpointsOf(device.toObject());
        image.insert("name", QFileInfo(image.value("image").toString()).fileName());
        image.insert("mountpoints", mounts);
        images << image;
    }
    return images;
}

QString ImageTools::copyTree(const QString &from, const QString &to, const std::atomic_bool &cancelled,
                             const Progress &progress, qint64 skipAbove) {
    qint64 total = 0;
    {
        QDirIterator sizes(from, QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (sizes.hasNext()) {
            const qint64 size = sizes.nextFileInfo().size();
            if (skipAbove <= 0 || size <= skipAbove)
                total += size;
        }
    }
    if (!QDir().mkpath(to))
        return QStringLiteral("%1 could not be created").arg(to);
    qint64 done = 0;
    QElapsedTimer clock;
    clock.start();
    QByteArray buffer(4 * 1024 * 1024, Qt::Uninitialized);
    QDirIterator walk(from, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        const QFileInfo entry = walk.nextFileInfo();
        const QString target = to + "/" + QDir(from).relativeFilePath(entry.filePath());
        if (entry.isSymLink()) {
            QFile::link(entry.symLinkTarget(), target);
            continue;
        }
        if (entry.isDir()) {
            QDir().mkpath(target);
            continue;
        }
        if (skipAbove > 0 && entry.size() > skipAbove)
            continue;  // left for the caller (e.g. a split install.wim)
        QFile in(entry.filePath()), out(target);
        if (!in.open(QIODevice::ReadOnly))
            return QStringLiteral("%1 could not be read").arg(entry.fileName());
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QStringLiteral("%1 could not be written; is there room?").arg(target);
        for (;;) {
            if (cancelled)
                return QStringLiteral("cancelled");
            const qint64 n = in.read(buffer.data(), buffer.size());
            if (n < 0)
                return QStringLiteral("%1 could not be read").arg(entry.fileName());
            if (n == 0)
                break;
            if (out.write(buffer.constData(), n) != n)
                return QStringLiteral("%1 could not be written; is there room?").arg(target);
            done += n;
            if (clock.elapsed() > 250) {
                progress(done, total);
                clock.restart();
            }
        }
    }
    progress(done, total);
    return {};
}

QString ImageTools::extract(const QString &image, const QString &to, const std::atomic_bool &cancelled, const Progress &progress) {
    QStringList mounts;
    QString error;
    const QString loop = mount(image, &mounts, &error);
    if (loop.isEmpty())
        return error;
    // Each partition of a disk image gets a folder of its own.
    for (int i = 0; i < mounts.size() && error.isEmpty(); ++i) {
        const QString target = mounts.size() == 1 ? to : to + "/" + QFileInfo(mounts[i]).fileName();
        error = copyTree(mounts[i], target, cancelled, progress);
    }
    unmount(loop);
    return error;
}

QString ImageTools::decompress(const QStringList &command, const QString &to, const std::atomic_bool &cancelled, const Progress &progress) {
    QProcess process;
    process.start(command.first(), command.mid(1));
    if (!process.waitForStarted())
        return QStringLiteral("%1 is not installed").arg(command.first());
    QFile out(to);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("%1 could not be created").arg(to);
    qint64 done = 0;
    QElapsedTimer clock;
    clock.start();
    while (process.state() != QProcess::NotRunning || process.bytesAvailable() > 0) {
        if (cancelled) {
            process.kill();
            process.waitForFinished();
            out.remove();
            return QStringLiteral("cancelled");
        }
        if (process.bytesAvailable() == 0)
            process.waitForReadyRead(200);
        const QByteArray chunk = process.readAllStandardOutput();
        if (!chunk.isEmpty() && out.write(chunk) != chunk.size()) {
            process.kill();
            return QStringLiteral("%1 could not be written; is there room?").arg(to);
        }
        done += chunk.size();
        if (clock.elapsed() > 250) {
            progress(done, 0);
            clock.restart();
        }
    }
    if (process.exitCode() != 0) {
        out.remove();
        return QStringLiteral("The image could not be decompressed; it may be damaged");
    }
    progress(done, 0);
    return {};
}
