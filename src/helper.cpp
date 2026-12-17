#include "helper.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/fs.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "devices.h"
#include "imageinfo.h"

namespace {

constexpr qint64 blockSize = 4 * 1024 * 1024;
constexpr qint64 syncEvery = 64 * 1024 * 1024;
constexpr qint64 fat32Limit = 4294967295LL;

// Progress spans several copies (Windows, OpenCore), so it carries an offset.
qint64 progressBase = 0;
qint64 progressTotal = 0;

void say(const QString &line) {
    std::fputs(line.toUtf8().constData(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void stage(const char *code) { say(QStringLiteral("STAGE ") + code); }

int fail(const QString &message) {
    say("ERROR " + message.simplified());
    return 1;
}

bool stdinCancelled() {
    static bool cancelled = false;
    if (cancelled)
        return true;
    pollfd fd{STDIN_FILENO, POLLIN, 0};
    if (poll(&fd, 1, 0) > 0) {
        char buffer[64];
        const ssize_t n = read(STDIN_FILENO, buffer, sizeof buffer);
        if (n <= 0 || QByteArray(buffer, int(n)).contains("cancel"))
            cancelled = true;
    }
    return cancelled;
}

void reportProgress(qint64 done, qint64 total) {
    if (progressTotal > 0)
        say(QStringLiteral("PROGRESS %1 %2").arg(progressBase + done).arg(progressTotal));
    else
        say(QStringLiteral("PROGRESS %1 %2").arg(done).arg(total));
}

struct Tool {
    bool ok;
    QString output;
};

Tool tool(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, arguments);
    if (!process.waitForStarted(10000))
        return {false, QStringLiteral("%1 could not be started").arg(program)};
    process.waitForFinished(-1);
    const QString output = QString::fromLocal8Bit(process.readAll()).trimmed();
    return {process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
            output.isEmpty() ? program : output.section('\n', -3)};
}

bool have(const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); }

QMap<QString, QString> options(const QStringList &arguments) {
    QMap<QString, QString> found;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString arg = arguments[i];
        if (!arg.startsWith("--"))
            continue;
        const bool hasValue = i + 1 < arguments.size() && !arguments[i + 1].startsWith("--");
        found.insert(arg.mid(2), hasValue ? arguments[++i] : QStringLiteral("1"));
    }
    return found;
}

QVariantMap describe(const QString &device) {
    // lsblk's whole output is needed, not the tail tool() keeps for errors.
    QProcess process;
    process.start("lsblk", {"-J", "-b", "-o", Devices::lsblkColumns()});
    process.waitForFinished(-1);
    for (const QVariant &drive : Devices::parse(process.readAllStandardOutput()))
        if (drive.toMap().value("path").toString() == device)
            return drive.toMap();
    return {};
}

// The checks every destructive operation makes, whatever the window decided.
QString checkTarget(const QString &device, bool allowInternal, QVariantMap *drive) {
    if (!Devices::isDiskPath(device) || !QFileInfo::exists("/sys/block/" + device.section('/', -1)))
        return QStringLiteral("%1 is not a whole disk").arg(device);
    *drive = describe(device);
    if (drive->isEmpty())
        return QStringLiteral("%1 was not found").arg(device);
    if (drive->value("system").toBool())
        return QStringLiteral("%1 holds the running system and will not be touched").arg(device);
    if (!allowInternal && !drive->value("removable").toBool())
        return QStringLiteral("%1 is an internal disk; enable internal disks to use it").arg(device);
    return {};
}

QString unmountAll(const QVariantMap &drive) {
    stage("unmount");
    for (const QVariant &value : drive.value("partitions").toList()) {
        const QVariantMap part = value.toMap();
        const QString mount = part.value("mountpoint").toString();
        if (mount.isEmpty())
            continue;
        if (mount == "[SWAP]") {
            tool("swapoff", {part.value("path").toString()});
            continue;
        }
        if (!tool("umount", {part.value("path").toString()}).ok && !tool("umount", {"-l", mount}).ok)
            return QStringLiteral("%1 could not be unmounted").arg(mount);
    }
    return {};
}

void settle() {
    tool("udevadm", {"settle", "--timeout=10"});
}

// A new partition table, one entry per line of sfdisk's script.
QString partition(const QString &device, const QString &script) {
    stage("partition");
    tool("wipefs", {"-a", "-q", device});
    QProcess sfdisk;
    sfdisk.setProcessChannelMode(QProcess::MergedChannels);
    sfdisk.start("sfdisk", {"-q", "--wipe", "always", device});
    if (!sfdisk.waitForStarted(10000))
        return QStringLiteral("sfdisk could not be started");
    sfdisk.write(script.toUtf8());
    sfdisk.closeWriteChannel();
    sfdisk.waitForFinished(-1);
    if (sfdisk.exitCode() != 0)
        return QString::fromLocal8Bit(sfdisk.readAll()).trimmed();
    tool("partprobe", {device});
    settle();
    // The partition nodes appear a moment after the table is read.
    for (int i = 0; i < 50 && !QFile::exists(Devices::partitionPath(device, 1)); ++i)
        QThread::msleep(100);
    return QFile::exists(Devices::partitionPath(device, 1)) ? QString() : QStringLiteral("The new partition did not appear");
}

QString fatLabel(const QString &label, const QString &fallback) {
    QString clean;
    for (const QChar c : label.toUpper())
        if (c.isLetterOrNumber() || c == '_' || c == '-')
            clean += c;
    clean = clean.left(11);
    return clean.isEmpty() ? fallback : clean;
}

QString makeFilesystem(const QString &part, const QString &fs, const QString &label) {
    stage("filesystem");
    Tool result{false, {}};
    if (fs == "fat32")
        result = tool("mkfs.fat", {"-F", "32", "-n", fatLabel(label, "USB"), part});
    else if (fs == "exfat")
        result = tool("mkfs.exfat", {"-L", label.left(15).isEmpty() ? "USB" : label.left(15), part});
    else if (fs == "ntfs")
        result = tool("mkfs.ntfs", {"-Q", "-F", "-L", label.left(32), part});
    else if (fs == "ext4")
        result = tool("mkfs.ext4", {"-F", "-q", "-L", label.left(16), part});
    else if (fs == "btrfs")
        result = tool("mkfs.btrfs", {"-f", "-q", "-L", label.left(255), part});
    else
        return QStringLiteral("Unknown file system %1").arg(fs);
    return result.ok ? QString() : result.output;
}

QString filesystemTool(const QString &fs) {
    static const QMap<QString, QString> tools{{"fat32", "mkfs.fat"}, {"exfat", "mkfs.exfat"}, {"ntfs", "mkfs.ntfs"},
                                              {"ext4", "mkfs.ext4"}, {"btrfs", "mkfs.btrfs"}};
    return tools.value(fs);
}

QString mountDir(const QString &name) {
    const QString dir = QStringLiteral("/run/gcp-usb-tools/%1-%2").arg(name).arg(getpid());
    QDir().mkpath(dir);
    return dir;
}

QString mount(const QString &source, const QString &dir, const QStringList &extra = {}) {
    const Tool result = tool("mount", extra + QStringList{source, dir});
    return result.ok ? QString() : result.output;
}

void unmount(const QString &dir) {
    tool("sync", {});
    if (!tool("umount", {dir}).ok)
        tool("umount", {"-l", dir});
    QDir().rmdir(dir);
}

qint64 treeSize(const QString &dir, qint64 skipAbove = -1) {
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const qint64 size = it.fileInfo().size();
        if (skipAbove < 0 || size <= skipAbove)
            total += size;
    }
    return total;
}

// Copies a folder's contents into another, adding to the shared progress.
// Files larger than skipAbove are left for the caller (a split install.wim).
QString copyTree(const QString &from, const QString &to, qint64 skipAbove = -1) {
    QDir().mkpath(to);
    QDirIterator it(from, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString target = to + "/" + QDir(from).relativeFilePath(it.filePath());
        if (it.fileInfo().isDir()) {
            QDir().mkpath(target);
            continue;
        }
        if (skipAbove >= 0 && it.fileInfo().size() > skipAbove)
            continue;
        const int in = open(QFile::encodeName(it.filePath()).constData(), O_RDONLY | O_CLOEXEC);
        const int out = open(QFile::encodeName(target).constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (in < 0 || out < 0) {
            if (in >= 0)
                close(in);
            if (out >= 0)
                close(out);
            return QStringLiteral("Could not copy %1: %2").arg(it.fileName(), QString::fromLocal8Bit(std::strerror(errno)));
        }
        const Helper::CopyResult copied = Helper::copyStream(in, out, it.fileInfo().size(), stdinCancelled, reportProgress);
        close(in);
        if (close(out) != 0 && copied.ok)
            return QStringLiteral("Could not finish writing %1").arg(it.fileName());
        if (copied.cancelled)
            return QStringLiteral("cancelled");
        if (!copied.ok)
            return copied.error;
        progressBase += copied.bytes;
    }
    return {};
}

int finish(const QString &error) {
    if (error == "cancelled") {
        say("CANCELLED");
        return 2;
    }
    if (!error.isEmpty())
        return fail(error);
    stage("done");
    say("DONE");
    return 0;
}

// A child process writing to a pipe we read, for decompressing on the fly.
int spawnReader(const QStringList &command, pid_t *pid) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    *pid = fork();
    if (*pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        QList<QByteArray> storage;
        std::vector<char *> argv;
        for (const QString &part : command)
            storage << QFile::encodeName(part);
        for (QByteArray &part : storage)
            argv.push_back(part.data());
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(fds[1]);
    return fds[0];
}

int writeImage(const QMap<QString, QString> &opts) {
    const QString image = opts.value("image"), device = opts.value("device");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    const QVariantMap info = ImageInfo::inspect(image);
    if (info.value("size").toLongLong() <= 0)
        return fail(QStringLiteral("%1 could not be read").arg(image));
    const QString compression = info.value("compression").toString();
    const QStringList decompress = ImageInfo::decompressor(compression, image);
    if (!decompress.isEmpty() && !have(decompress.first()))
        return fail(QStringLiteral("%1 is needed to read this image").arg(decompress.first()));
    if (compression.isEmpty() && info.value("size").toLongLong() > drive.value("size").toLongLong())
        return fail(QStringLiteral("The image is larger than the drive"));
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);

    pid_t child = 0;
    const int in = decompress.isEmpty() ? open(QFile::encodeName(image).constData(), O_RDONLY | O_CLOEXEC)
                                        : spawnReader(decompress, &child);
    if (in < 0)
        return fail(QStringLiteral("%1 could not be opened").arg(image));
    // O_EXCL on a block device fails while anything still holds it mounted.
    const int out = open(QFile::encodeName(device).constData(), O_WRONLY | O_EXCL | O_CLOEXEC);
    if (out < 0) {
        close(in);
        return fail(QStringLiteral("%1 is busy: %2").arg(device, QString::fromLocal8Bit(std::strerror(errno))));
    }
    stage("write");
    const qint64 total = decompress.isEmpty() ? info.value("size").toLongLong() : 0;
    const Helper::CopyResult written = Helper::copyStream(in, out, total, stdinCancelled, reportProgress);
    close(in);
    if (child > 0) {
        int status = 0;
        if (written.cancelled)
            kill(child, SIGTERM);
        waitpid(child, &status, 0);
        if (!written.cancelled && written.ok && (!WIFEXITED(status) || WEXITSTATUS(status) != 0)) {
            close(out);
            return fail(QStringLiteral("The image could not be decompressed; it may be damaged"));
        }
    }
    stage("sync");
    fsync(out);
    ioctl(out, BLKFLSBUF, 0);
    close(out);
    if (written.cancelled)
        return finish("cancelled");
    if (!written.ok)
        return fail(written.error);
    if (written.bytes > drive.value("size").toLongLong())
        return fail(QStringLiteral("The image is larger than the drive"));

    if (opts.contains("verify")) {
        stage("verify");
        const int check = open(QFile::encodeName(device).constData(), O_RDONLY | O_CLOEXEC);
        if (check < 0)
            return fail(QStringLiteral("%1 could not be read back").arg(device));
        // Read exactly what was written, hashing it the same way.
        QCryptographicHash hash(QCryptographicHash::Sha256);
        QByteArray buffer(blockSize, Qt::Uninitialized);
        qint64 done = 0;
        QElapsedTimer clock;
        clock.start();
        while (done < written.bytes) {
            if (stdinCancelled()) {
                close(check);
                return finish("cancelled");
            }
            const qint64 want = qMin<qint64>(blockSize, written.bytes - done);
            const ssize_t n = read(check, buffer.data(), size_t(want));
            if (n <= 0) {
                close(check);
                return fail(QStringLiteral("Reading the drive back failed"));
            }
            hash.addData(QByteArrayView(buffer.constData(), n));
            done += n;
            if (clock.elapsed() > 250) {
                reportProgress(done, written.bytes);
                clock.restart();
            }
        }
        close(check);
        if (hash.result() != written.sha256)
            return fail(QStringLiteral("Verification failed: the drive does not hold what was written. The drive may be failing"));
    }
    tool("blockdev", {"--rereadpt", device});
    settle();
    return finish({});
}

int format(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device"), fs = opts.value("fs", "fat32"), table = opts.value("table", "gpt");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    const QString needed = filesystemTool(fs);
    if (needed.isEmpty() || !have(needed))
        return fail(QStringLiteral("%1 is needed for this file system").arg(needed.isEmpty() ? fs : needed));
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);
    const bool linuxFs = fs == "ext4" || fs == "btrfs";
    QString type;
    if (table == "gpt")
        type = linuxFs ? "0FC63DAF-8483-4772-8E79-3D69D8477DE4" : "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7";
    else
        type = linuxFs ? "83" : (fs == "fat32" ? "c" : "7");
    const QString script = QStringLiteral("label: %1\n,,%2\n").arg(table == "gpt" ? "gpt" : "dos", type);
    if (const QString problem = partition(device, script); !problem.isEmpty())
        return fail(problem);
    const QString part = Devices::partitionPath(device, 1);
    if (const QString problem = makeFilesystem(part, fs, opts.value("label")); !problem.isEmpty())
        return fail(problem);
    // A fresh ext4 or btrfs root belongs to root; hand it to the user.
    if (linuxFs && opts.contains("owner")) {
        const QString dir = mountDir("format");
        if (mount(part, dir).isEmpty()) {
            tool("chown", {opts.value("owner"), dir});
            unmount(dir);
        }
    }
    settle();
    return finish({});
}

int windows(const QMap<QString, QString> &opts) {
    const QString image = opts.value("image"), device = opts.value("device"), table = opts.value("table", "gpt");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    if (!have("mkfs.fat"))
        return fail("mkfs.fat is needed (dosfstools)");

    // Look inside before erasing anything.
    stage("inspect");
    const QString iso = mountDir("iso");
    if (const QString problem = mount(image, iso, {"-o", "loop,ro"}); !problem.isEmpty())
        return fail(problem);
    QString sources;
    for (const QString &name : QDir(iso).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (name.compare("sources", Qt::CaseInsensitive) == 0)
            sources = iso + "/" + name;
    if (sources.isEmpty()) {
        unmount(iso);
        return fail("This ISO has no sources folder: it is not Windows Setup");
    }
    QString bigWim;
    for (const QFileInfo &file : QDir(sources).entryInfoList({"install.wim", "install.esd"}, QDir::Files))
        if (file.size() > fat32Limit)
            bigWim = file.filePath();
    if (!bigWim.isEmpty() && !have("wimlib-imagex")) {
        unmount(iso);
        return fail("This ISO has an install image over 4 GB; wimlib is needed to split it for FAT32");
    }
    const qint64 total = treeSize(iso, fat32Limit) + (bigWim.isEmpty() ? 0 : QFileInfo(bigWim).size());
    if (total > drive.value("size").toLongLong()) {
        unmount(iso);
        return fail("The drive is too small for this ISO");
    }
    if (const QString problem = unmountAll(drive); !problem.isEmpty()) {
        unmount(iso);
        return fail(problem);
    }
    const QString script = table == "gpt" ? QStringLiteral("label: gpt\n,,EBD0A0A2-B9E5-4433-87C0-68B6B72699C7\n")
                                          : QStringLiteral("label: dos\n,,c,*\n");
    QString problem = partition(device, script);
    const QString part = Devices::partitionPath(device, 1);
    if (problem.isEmpty())
        problem = makeFilesystem(part, "fat32", opts.value("label", "WINDOWS"));
    const QString usb = mountDir("usb");
    if (problem.isEmpty())
        problem = mount(part, usb);
    if (problem.isEmpty()) {
        stage("copy");
        progressBase = 0;
        progressTotal = total;
        problem = copyTree(iso, usb, fat32Limit);
    }
    if (problem.isEmpty() && !bigWim.isEmpty()) {
        stage("split");
        QString sourcesOut = usb + "/" + QFileInfo(sources).fileName();
        QDir().mkpath(sourcesOut);
        const Tool split = tool("wimlib-imagex", {"split", bigWim, sourcesOut + "/install.swm", "3800"});
        if (!split.ok)
            problem = split.output;
    }
    if (problem.isEmpty())
        stage("sync");
    unmount(usb);
    unmount(iso);
    return finish(problem);
}

int opencoreUsb(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device"), efi = opts.value("efi");
    const QString recovery = opts.value("recovery"), offline = opts.value("offline");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    if (!QFile::exists(efi + "/OC/config.plist") || !QFile::exists(efi + "/BOOT/BOOTx64.efi"))
        return fail("The EFI folder must hold BOOT/BOOTx64.efi and OC/config.plist");
    if (!recovery.isEmpty() && !QFile::exists(recovery + "/BaseSystem.dmg") && !QFile::exists(recovery + "/RecoveryImage.dmg"))
        return fail("The recovery folder must hold BaseSystem.dmg and BaseSystem.chunklist");
    if (!offline.isEmpty() && !have("mkfs.exfat"))
        return fail("mkfs.exfat is needed (exfatprogs)");
    const qint64 first = treeSize(efi) + (recovery.isEmpty() ? 0 : treeSize(recovery));
    const qint64 second = offline.isEmpty() ? 0 : treeSize(offline);
    const qint64 efiSize = offline.isEmpty() ? drive.value("size").toLongLong() : 1024LL * 1024 * 1024;
    if (first + (64LL << 20) > efiSize || first + second + (1100LL << 20) > drive.value("size").toLongLong())
        return fail("The drive is too small for these files");
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);

    const QString esp = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B";
    const QString script = offline.isEmpty()
        ? QStringLiteral("label: gpt\n,,%1\n").arg(esp)
        : QStringLiteral("label: gpt\nsize=1024MiB,type=%1,name=\"OPENCORE\"\n,,EBD0A0A2-B9E5-4433-87C0-68B6B72699C7,name=\"INSTALADOR\"\n").arg(esp);
    QString problem = partition(device, script);
    if (problem.isEmpty())
        problem = makeFilesystem(Devices::partitionPath(device, 1), "fat32", "OPENCORE");
    if (problem.isEmpty() && !offline.isEmpty())
        problem = makeFilesystem(Devices::partitionPath(device, 2), "exfat", "INSTALADOR");
    progressBase = 0;
    progressTotal = first + second;
    if (problem.isEmpty()) {
        const QString dir = mountDir("opencore");
        problem = mount(Devices::partitionPath(device, 1), dir);
        if (problem.isEmpty()) {
            stage("copy");
            problem = copyTree(efi, dir + "/EFI");
            if (problem.isEmpty() && !recovery.isEmpty()) {
                // Only the recovery image and its checksum list belong there.
                for (const QFileInfo &file : QDir(recovery).entryInfoList({"BaseSystem.*", "RecoveryImage.*"}, QDir::Files))
                    if (problem.isEmpty()) {
                        QDir().mkpath(dir + "/com.apple.recovery.boot");
                        QFile::remove(dir + "/com.apple.recovery.boot/" + file.fileName());
                        const int in = open(QFile::encodeName(file.filePath()).constData(), O_RDONLY | O_CLOEXEC);
                        const int out = open(QFile::encodeName(dir + "/com.apple.recovery.boot/" + file.fileName()).constData(),
                                             O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
                        const Helper::CopyResult copied = Helper::copyStream(in, out, file.size(), stdinCancelled, reportProgress);
                        close(in);
                        close(out);
                        if (copied.cancelled)
                            problem = "cancelled";
                        else if (!copied.ok)
                            problem = copied.error;
                        progressBase += copied.bytes;
                    }
            }
            unmount(dir);
        }
    }
    if (problem.isEmpty() && !offline.isEmpty()) {
        const QString dir = mountDir("installer");
        problem = mount(Devices::partitionPath(device, 2), dir);
        if (problem.isEmpty()) {
            problem = copyTree(offline, dir);
            unmount(dir);
        }
    }
    settle();
    return finish(problem);
}

int backup(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device"), output = opts.value("output");
    QVariantMap drive;
    // Reading changes nothing, so internal disks are fine; the system disk too
    // is refused only because reading it while in use makes a broken image.
    if (const QString problem = checkTarget(device, true, &drive); !problem.isEmpty())
        return fail(problem);
    const int in = open(QFile::encodeName(device).constData(), O_RDONLY | O_CLOEXEC);
    if (in < 0)
        return fail(QStringLiteral("%1 could not be read").arg(device));
    const int out = open(QFile::encodeName(output).constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (out < 0) {
        close(in);
        return fail(QStringLiteral("%1 could not be created: %2").arg(output, QString::fromLocal8Bit(std::strerror(errno))));
    }
    if (opts.contains("owner"))
        tool("chown", {opts.value("owner"), output});
    stage("read");
    const Helper::CopyResult copied = Helper::copyStream(in, out, drive.value("size").toLongLong(), stdinCancelled, reportProgress);
    close(in);
    fsync(out);
    close(out);
    if (!copied.ok || copied.cancelled)
        QFile::remove(output);
    if (copied.cancelled)
        return finish("cancelled");
    if (!copied.ok)
        return fail(copied.error);
    say("SHA256 " + QString::fromLatin1(copied.sha256.toHex()));
    return finish({});
}

} // namespace

Helper::CopyResult Helper::copyStream(int in, int out, qint64 total, bool (*cancelled)(), void (*progress)(qint64, qint64)) {
    CopyResult result;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(blockSize, Qt::Uninitialized);
    qint64 sinceSync = 0;
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        if (cancelled && cancelled()) {
            result.cancelled = true;
            return result;
        }
        // Fill the whole block when the source is a pipe that delivers less.
        qint64 filled = 0;
        while (filled < blockSize) {
            const ssize_t n = read(in, buffer.data() + filled, size_t(blockSize - filled));
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0) {
                result.error = QStringLiteral("Reading failed: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
                return result;
            }
            if (n == 0)
                break;
            filled += n;
        }
        if (filled == 0)
            break;
        qint64 written = 0;
        while (written < filled) {
            const ssize_t n = write(out, buffer.constData() + written, size_t(filled - written));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                result.error = errno == ENOSPC ? QStringLiteral("The drive is full")
                                               : QStringLiteral("Writing failed: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
                return result;
            }
            written += n;
        }
        hash.addData(QByteArrayView(buffer.constData(), filled));
        result.bytes += filled;
        sinceSync += filled;
        // Flushing as it goes keeps the progress honest: without it the bar
        // reaches the end while gigabytes still wait in memory.
        if (sinceSync >= syncEvery) {
            fdatasync(out);
            sinceSync = 0;
        }
        if (progress && clock.elapsed() > 250) {
            progress(result.bytes, total);
            clock.restart();
        }
        if (filled < blockSize)
            break;
    }
    if (progress)
        progress(result.bytes, total);
    result.sha256 = hash.result();
    result.ok = true;
    return result;
}

int Helper::run(const QStringList &arguments) {
    if (geteuid() != 0)
        return fail("The helper must run as root (through pkexec)");
    signal(SIGPIPE, SIG_IGN);
    const QString operation = arguments.value(0);
    const QMap<QString, QString> opts = options(arguments.mid(1));
    if (operation == "write")
        return writeImage(opts);
    if (operation == "format")
        return format(opts);
    if (operation == "windows")
        return windows(opts);
    if (operation == "opencore")
        return opencoreUsb(opts);
    if (operation == "backup")
        return backup(opts);
    return fail(QStringLiteral("Unknown operation %1").arg(operation));
}
