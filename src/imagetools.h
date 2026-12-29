#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>

#include <atomic>
#include <functional>

// Mounting and extracting disk images as the user, through udisks: no root,
// nothing written to the image. Every function here blocks, so the Backend
// calls them from a worker thread.
namespace ImageTools {

using Progress = std::function<void(qint64 done, qint64 total)>;

// "Mapped file x.iso as /dev/loop3." → "/dev/loop3"
QString parseLoopSetup(const QString &output);
// losetup -J -l → [{loop, image}], only loops backed by a file.
QVariantList parseLosetup(const QByteArray &json);

// Attaches the image read-only and mounts every file system in it
// (the whole image, or each partition). Returns the loop device.
QString mount(const QString &image, QStringList *mountpoints, QString *error);
// Unmounts what is mounted from the loop device and detaches it.
QString unmount(const QString &loop);
// Images attached now: [{loop, image, name, mountpoints}].
QVariantList attached();

// Copies a folder tree, counting bytes for the progress bar. Returns an
// error, or "" when done; stops early when cancelled. Files larger than
// skipAbove (when > 0) are left out, for a caller that writes them another way
// (e.g. an install.wim split to fit FAT32).
QString copyTree(const QString &from, const QString &to, const std::atomic_bool &cancelled,
                 const Progress &progress, qint64 skipAbove = 0);
// Mounts the image, copies all it holds into `to`, and lets it go again.
QString extract(const QString &image, const QString &to, const std::atomic_bool &cancelled, const Progress &progress);
// Decompresses image.img.xz (gz, zst, bz2) into `to`.
QString decompress(const QStringList &command, const QString &to, const std::atomic_bool &cancelled, const Progress &progress);
}
