#include "helper.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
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
#include <sys/sysmacros.h>

#include <functional>
#include <sys/wait.h>
#include <unistd.h>

#include "devices.h"
#include "imageinfo.h"
#include "unattend.h"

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

// Operations without a byte count (formatting) report how many of their
// steps are done, so the bar still moves.
void step(int done, int total) { say(QStringLiteral("STEP %1 %2").arg(done).arg(total)); }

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
    if (!sfdisk.waitForFinished(-1) || sfdisk.exitStatus() != QProcess::NormalExit || sfdisk.exitCode() != 0) {
        const auto error = QString::fromLocal8Bit(sfdisk.readAll()).trimmed();
        return error.isEmpty() ? QStringLiteral("sfdisk failed") : error;
    }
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

// Reads back the first `bytes` of a device and compares their SHA-256 with
// what was written. Returns -1 when they match, or the helper's exit code.
int verifyDevice(const QString &device, qint64 bytes, const QByteArray &sha256) {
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
    while (done < bytes) {
        if (stdinCancelled()) {
            close(check);
            return finish("cancelled");
        }
        const qint64 want = qMin<qint64>(blockSize, bytes - done);
        const ssize_t n = read(check, buffer.data(), size_t(want));
        if (n <= 0) {
            close(check);
            return fail(QStringLiteral("Reading the drive back failed"));
        }
        hash.addData(QByteArrayView(buffer.constData(), n));
        done += n;
        if (clock.elapsed() > 250) {
            reportProgress(done, bytes);
            clock.restart();
        }
    }
    close(check);
    if (hash.result() != sha256)
        return fail(QStringLiteral("Verification failed: the drive does not hold what was written. The drive may be failing"));
    return -1;
}

// A disk to read from: any whole disk, the running system's included, since
// reading changes nothing on it.
QString checkSource(const QString &device, QVariantMap *drive) {
    if (!Devices::isDiskPath(device))
        return QStringLiteral("%1 is not a whole disk").arg(device);
    *drive = describe(device);
    if (drive->isEmpty())
        return QStringLiteral("%1 was not found; was it removed?").arg(device);
    return {};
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

    if (opts.contains("verify"))
        if (const int stopped = verifyDevice(device, written.bytes, written.sha256); stopped >= 0)
            return stopped;
    tool("blockdev", {"--rereadpt", device});
    settle();
    return finish({});
}

int format(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device"), fs = opts.value("fs", "fat32"), table = opts.value("table", "gpt");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    if (table != "gpt" && table != "mbr")
        return fail(QStringLiteral("Unknown partition scheme"));
    for (const auto *required : {"sfdisk", "wipefs"})
        if (!have(required))
            return fail(QStringLiteral("%1 is required before formatting").arg(required));
    const QString needed = filesystemTool(fs);
    if (needed.isEmpty() || !have(needed))
        return fail(QStringLiteral("%1 is needed for this file system").arg(needed.isEmpty() ? fs : needed));
    step(0, 4);
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);
    step(1, 4);
    const bool linuxFs = fs == "ext4" || fs == "btrfs";
    QString type;
    if (table == "gpt")
        type = linuxFs ? "0FC63DAF-8483-4772-8E79-3D69D8477DE4" : "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7";
    else
        type = linuxFs ? "83" : (fs == "fat32" ? "c" : "7");
    const QString script = QStringLiteral("label: %1\n,,%2\n").arg(table == "gpt" ? "gpt" : "dos", type);
    if (const QString problem = partition(device, script); !problem.isEmpty())
        return fail(problem);
    step(2, 4);
    const QString part = Devices::partitionPath(device, 1);
    if (const QString problem = makeFilesystem(part, fs, opts.value("label")); !problem.isEmpty())
        return fail(problem);
    step(3, 4);
    // A fresh ext4 or btrfs root belongs to root; hand it to the user.
    if (linuxFs && opts.contains("owner")) {
        const QString dir = mountDir("format");
        if (mount(part, dir).isEmpty()) {
            tool("chown", {opts.value("owner"), dir});
            unmount(dir);
        }
    }
    settle();
    step(4, 4);
    return finish({});
}

// The Windows Setup answers chosen on the Write page, from --win-* options.
Unattend::Options windowsOptions(const QMap<QString, QString> &opts) {
    Unattend::Options options;
    options.bypassRequirements = opts.contains("win-bypass");
    options.bypassOnlineAccount = opts.contains("win-online");
    options.localAccount = opts.value("win-user").left(20);
    options.skipPrivacy = opts.contains("win-privacy");
    options.locale = opts.value("win-locale");
    options.disableBitLocker = opts.contains("win-bitlocker");
    options.wingetApps = opts.value("win-apps").split(',', Qt::SkipEmptyParts);
    return options;
}

QString writeFile(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size())
        return QStringLiteral("Could not write %1").arg(QFileInfo(path).fileName());
    return {};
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
    const Unattend::Options answers = windowsOptions(opts);
    if (problem.isEmpty() && answers.any()) {
        stage("answers");
        problem = writeFile(usb + "/autounattend.xml", Unattend::build(answers));
        if (problem.isEmpty() && !answers.wingetApps.isEmpty())
            problem = writeFile(usb + "/" + Unattend::appsScriptOnStick, Unattend::appsScript(answers.wingetApps));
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
    // Reading changes nothing, so any disk will do, the system's too; the
    // window warns that a disk in use is best copied from a live stick.
    if (const QString problem = checkSource(device, &drive); !problem.isEmpty())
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

// Copies a whole disk onto another, sector for sector: partitions, boot
// loaders, encryption and free space alike. The source is only read.
int cloneDisk(const QMap<QString, QString> &opts) {
    const QString source = opts.value("source"), device = opts.value("device");
    QVariantMap from, drive;
    if (const QString problem = checkSource(source, &from); !problem.isEmpty())
        return fail(problem);
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    if (source == device)
        return fail(QStringLiteral("The source and the destination are the same disk"));
    const qint64 size = from.value("size").toLongLong();
    if (size > drive.value("size").toLongLong())
        return fail(QStringLiteral("The destination is smaller than the source"));
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);
    const int in = open(QFile::encodeName(source).constData(), O_RDONLY | O_CLOEXEC);
    if (in < 0)
        return fail(QStringLiteral("%1 could not be read").arg(source));
    const int out = open(QFile::encodeName(device).constData(), O_WRONLY | O_EXCL | O_CLOEXEC);
    if (out < 0) {
        close(in);
        return fail(QStringLiteral("%1 is busy: %2").arg(device, QString::fromLocal8Bit(std::strerror(errno))));
    }
    stage("clone");
    const Helper::CopyResult copied = Helper::copyStream(in, out, size, stdinCancelled, reportProgress);
    close(in);
    stage("sync");
    fsync(out);
    ioctl(out, BLKFLSBUF, 0);
    close(out);
    if (copied.cancelled)
        return finish("cancelled");
    if (!copied.ok)
        return fail(copied.error);
    if (opts.contains("verify"))
        if (const int stopped = verifyDevice(device, copied.bytes, copied.sha256); stopped >= 0)
            return stopped;
    // On a larger destination, GPT's backup copy belongs at the new end; the
    // copied partitions stay as they were, and the free space follows them.
    if (drive.value("size").toLongLong() > size && have("sgdisk"))
        tool("sgdisk", {"-e", device});
    tool("blockdev", {"--rereadpt", device});
    settle();
    say("SHA256 " + QString::fromLatin1(copied.sha256.toHex()));
    return finish({});
}

// Checks each file system on a drive with its own tool and repairs what
// the tool can repair safely. Reports one REPORT line per partition:
// "REPORT <partition> <clean|fixed|failed|checked|unsupported|missing> <fs>".
int repair(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device");
    QVariantMap drive;
    if (const QString problem = checkTarget(device, opts.contains("allow-internal"), &drive); !problem.isEmpty())
        return fail(problem);
    if (const QString problem = unmountAll(drive); !problem.isEmpty())
        return fail(problem);
    const QVariantList parts = drive.value("partitions").toList();
    stage("repair");
    int index = 0;
    for (const QVariant &value : parts) {
        step(index++, int(parts.size()));
        if (stdinCancelled())
            return finish("cancelled");
        const QVariantMap part = value.toMap();
        const QString path = part.value("path").toString(), fs = part.value("fstype").toString();
        QString program;
        QStringList arguments;
        bool readOnly = false;
        if (fs == "vfat")
            program = "fsck.vfat", arguments = {"-a", "-w", path};
        else if (fs == "exfat")
            program = "fsck.exfat", arguments = {"-y", path};
        else if (fs == "ntfs")
            program = "ntfsfix", arguments = {"-d", path};
        else if (fs == "ext2" || fs == "ext3" || fs == "ext4")
            program = "e2fsck", arguments = {"-f", "-y", path};
        else if (fs == "btrfs")
            // btrfs's own repair can make things worse; only check, and say so.
            program = "btrfs", arguments = {"check", "--readonly", path}, readOnly = true;
        if (program.isEmpty()) {
            say(QStringLiteral("REPORT %1 unsupported %2").arg(path, fs.isEmpty() ? "-" : fs));
            continue;
        }
        if (!have(program)) {
            say(QStringLiteral("REPORT %1 missing %2").arg(path, program));
            continue;
        }
        QProcess check;
        check.setProcessChannelMode(QProcess::MergedChannels);
        check.start(program, arguments);
        check.waitForFinished(-1);
        const int code = check.exitStatus() == QProcess::NormalExit ? check.exitCode() : 8;
        // fsck's convention: 0 clean, 1 (and e2fsck's 2) errors corrected, 4 and up left.
        const char *result = code == 0 ? (readOnly ? "checked" : "clean") : (code <= 2 && !readOnly) ? "fixed" : "failed";
        say(QStringLiteral("REPORT %1 %2 %3").arg(path, result, fs));
    }
    step(int(parts.size()), int(parts.size()));
    tool("blockdev", {"--rereadpt", device});
    settle();
    return finish({});
}

// Reads every sector of a disk without writing anything, and counts the
// ones that can't be read. "REPORT surface <bad sectors>".
int surfaceScan(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device");
    QVariantMap drive;
    if (const QString problem = checkSource(device, &drive); !problem.isEmpty())
        return fail(problem);
    const int in = open(QFile::encodeName(device).constData(), O_RDONLY | O_CLOEXEC);
    if (in < 0)
        return fail(QStringLiteral("%1 could not be read").arg(device));
    const qint64 size = drive.value("size").toLongLong();
    stage("scan");
    QByteArray buffer(blockSize, Qt::Uninitialized);
    qint64 offset = 0, bad = 0;
    QElapsedTimer clock;
    clock.start();
    while (offset < size) {
        if (stdinCancelled()) {
            close(in);
            return finish("cancelled");
        }
        const qint64 want = qMin<qint64>(blockSize, size - offset);
        const ssize_t n = pread(in, buffer.data(), size_t(want), offset);
        if (n == want) {
            offset += n;
        } else {
            // Somewhere in this block a read fails: find which 4 KiB sectors.
            for (qint64 sector = offset; sector < offset + want; sector += 4096)
                if (pread(in, buffer.data(), 4096, sector) != 4096)
                    ++bad;
            offset += want;
        }
        // Don't fill the page cache with the whole disk.
        posix_fadvise(in, 0, offset, POSIX_FADV_DONTNEED);
        if (clock.elapsed() > 250) {
            reportProgress(offset, size);
            clock.restart();
        }
    }
    close(in);
    say(QStringLiteral("REPORT surface %1").arg(bad));
    return finish({});
}

// Whether a folder lives on the given disk, partitions and LUKS included.
bool folderOnDisk(const QString &folder, const QString &device) {
    struct stat info {};
    if (stat(QFile::encodeName(folder).constData(), &info) != 0)
        return false;
    const QString disk = QFileInfo(device).fileName();
    std::function<bool(const QString &)> on = [&](const QString &sysPath) {
        const QString real = QFileInfo(sysPath).canonicalFilePath();
        if (real.contains("/block/" + disk + "/") || real.endsWith("/block/" + disk))
            return true;
        // A mapped device (LUKS, LVM) sits on whatever its slaves are.
        for (const QString &slave : QDir(real + "/slaves").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (on("/sys/class/block/" + slave))
                return true;
        return false;
    };
    return on(QStringLiteral("/sys/dev/block/%1:%2").arg(major(info.st_dev)).arg(minor(info.st_dev)));
}

// Finds deleted and lost files with PhotoRec, by their content, into a
// folder on another disk. Reports "FOUND <files>" as it goes.
int recover(const QMap<QString, QString> &opts) {
    const QString device = opts.value("device"), output = opts.value("output");
    QVariantMap drive;
    if (const QString problem = checkSource(device, &drive); !problem.isEmpty())
        return fail(problem);
    if (!have("photorec"))
        return fail("PhotoRec is not installed");
    if (!QFileInfo(output).isDir())
        return fail(QStringLiteral("%1 is not a folder").arg(output));
    // Writing to the disk being searched would overwrite what may still be found.
    if (folderOnDisk(output, device))
        return fail("Choose a folder on another disk: saving onto the same disk overwrites the files being recovered");
    stage("recover");
    // PhotoRec draws its progress on a terminal; script gives it one.
    QProcess photorec;
    photorec.setProcessChannelMode(QProcess::MergedChannels);
    const QString command = QStringLiteral("photorec /log /d '%1/recup' /cmd '%2' partition_none,fileopt,everything,enable,search")
                                .arg(QString(output).replace('\'', "'\\''"), device);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("TERM", "xterm");
    environment.insert("COLUMNS", "200");
    environment.insert("LINES", "50");
    photorec.setProcessEnvironment(environment);
    photorec.setWorkingDirectory(output);
    photorec.start("script", {"-qfec", command, "/dev/null"});
    if (!photorec.waitForStarted())
        return fail("PhotoRec could not be started");
    static const QRegularExpression sectors(R"(Reading sector\s+(\d+)\s*/\s*(\d+))");
    static const QRegularExpression found(R"((\d+)\s+files?\s+(?:found|saved))");
    QByteArray tail;
    qint64 lastFound = -1;
    while (photorec.state() != QProcess::NotRunning) {
        if (stdinCancelled()) {
            photorec.kill();
            photorec.waitForFinished();
            if (opts.contains("owner"))
                tool("chown", {"-R", opts.value("owner"), output});
            return finish("cancelled");
        }
        photorec.waitForReadyRead(500);
        tail = (tail + photorec.readAll()).right(8192);
        const QString text = QString::fromLatin1(tail);
        auto sectorMatch = sectors.globalMatch(text);
        QRegularExpressionMatch last;
        while (sectorMatch.hasNext())
            last = sectorMatch.next();
        if (last.hasMatch())
            say(QStringLiteral("PROGRESS %1 %2").arg(last.captured(1).toLongLong() * 512).arg(last.captured(2).toLongLong() * 512));
        auto foundMatch = found.globalMatch(text);
        QRegularExpressionMatch count;
        while (foundMatch.hasNext())
            count = foundMatch.next();
        if (count.hasMatch() && count.captured(1).toLongLong() != lastFound) {
            lastFound = count.captured(1).toLongLong();
            say(QStringLiteral("FOUND %1").arg(lastFound));
        }
    }
    if (opts.contains("owner"))
        tool("chown", {"-R", opts.value("owner"), output});
    if (photorec.exitCode() != 0)
        return fail(QStringLiteral("PhotoRec stopped: %1").arg(QString::fromLatin1(tail).simplified().right(200)));
    return finish({});
}

// Installs the free recovery tools from the distribution's own packages.
int installTools(const QMap<QString, QString> &) {
    if (!have("pacman"))
        return fail("Install the testdisk package with your system's package manager");
    stage("install");
    const Tool installed = tool("pacman", {"-S", "--needed", "--noconfirm", "testdisk"});
    return installed.ok ? finish({}) : fail(installed.output);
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
    if (operation == "clone")
        return cloneDisk(opts);
    if (operation == "repair")
        return repair(opts);
    if (operation == "scan")
        return surfaceScan(opts);
    if (operation == "recover")
        return recover(opts);
    if (operation == "install-tools")
        return installTools(opts);
    return fail(QStringLiteral("Unknown operation %1").arg(operation));
}
