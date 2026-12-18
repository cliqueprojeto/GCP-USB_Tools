#pragma once

#include <QString>
#include <QList>

#include <atomic>
#include <functional>

// Lists and downloads full macOS installers (InstallAssistant.pkg) straight
// from Apple's software-update catalog, the same source softwareupdate uses
// on a Mac. This is the complete installer for an offline install — no Apple
// ID, no sign-in — not a recovery image. Nothing here is Apple software the
// app ships: it only points curl at Apple's own servers.
namespace MacosDownload {

using Progress = std::function<void(qint64 done, qint64 total)>;

struct Release {
    QString name;       // "macOS Sequoia"
    QString version;    // "15.8.4"
    QString build;      // "24H326"
    QString product;    // Apple's product id, e.g. "142-73801"
    QString url;        // the InstallAssistant.pkg URL
    qint64 size = 0;    // bytes
    QString date;       // Apple's post date, YYYY-MM-DD
};

// Reads Apple's catalog and each installer's details. Newest first. Reports
// progress as it reads the per-installer descriptions. Empty on failure.
QList<Release> catalog(const std::atomic_bool &cancelled, const Progress &progress = {});

struct Outcome {
    bool ok = false;
    QString error;
    QString path;       // the downloaded InstallAssistant.pkg
};

// Downloads one release's InstallAssistant.pkg into destDir, resuming a
// partial file if curl can. Reports bytes as it goes; stops when cancelled.
Outcome download(const Release &release, const QString &destDir,
                 const std::atomic_bool &cancelled, const Progress &progress);

} // namespace MacosDownload
