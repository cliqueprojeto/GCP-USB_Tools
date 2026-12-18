#include "macosdownload.h"

#include "plist.h"

#include <QDir>

#include <QElapsedTimer>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>

namespace {

// Apple's merged "others" catalog. The leading version numbers grow as Apple
// ships new majors; this index lists macOS 26 (Tahoe) down to 10.9, which is
// every installer worth offering. If Apple renames it, catalog() comes back
// empty and the page says so.
const QString kCatalogUrl = QStringLiteral(
    "https://swscan.apple.com/content/catalogs/others/"
    "index-26-15-14-13-12-10.16-10.15-10.14-10.13-10.12-10.11-10.10-10.9-"
    "mountainlion-lion-snowleopard-leopard.merged-1.sucatalog");

// A plain curl of a URL into memory, with a generic User-Agent so nothing of
// the user's is sent. Returns the body, or empty on any HTTP or network error.
QByteArray fetch(const QString &url, const std::atomic_bool &cancelled) {
    QProcess curl;
    curl.start("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools", url});
    if (!curl.waitForStarted(10000))
        return {};
    while (!curl.waitForFinished(200))
        if (cancelled.load()) {
            curl.kill();
            curl.waitForFinished(2000);
            return {};
        }
    if (curl.exitStatus() != QProcess::NormalExit || curl.exitCode() != 0)
        return {};
    return curl.readAllStandardOutput();
}

QString firstMatch(const QString &text, const QString &pattern) {
    const QRegularExpressionMatch m = QRegularExpression(pattern).match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

} // namespace

namespace MacosDownload {

QList<Release> catalog(const std::atomic_bool &cancelled, const Progress &progress) {
    const QByteArray body = fetch(kCatalogUrl, cancelled);
    if (body.isEmpty())
        return {};
    const QVariantMap root = Plist::parse(body).toMap();
    const QVariantMap products = root.value("Products").toMap();

    // Collect the products that carry a full installer.
    struct Pending { QString product, url, dist, date; qint64 size; };
    QList<Pending> pending;
    for (auto it = products.begin(); it != products.end(); ++it) {
        const QVariantMap p = it.value().toMap();
        for (const QVariant &pkg : p.value("Packages").toList()) {
            const QVariantMap package = pkg.toMap();
            const QString url = package.value("URL").toString();
            if (!url.endsWith("InstallAssistant.pkg"))
                continue;
            const QVariantMap dists = p.value("Distributions").toMap();
            const QString dist = dists.value("English").toString().isEmpty()
                                     ? (dists.isEmpty() ? QString() : dists.first().toString())
                                     : dists.value("English").toString();
            pending.append({it.key(), url, dist, p.value("PostDate").toDateTime().toString("yyyy-MM-dd"),
                            package.value("Size").toLongLong()});
            break;
        }
    }

    // The human name, version and build live in each installer's description.
    QList<Release> releases;
    for (int i = 0; i < pending.size(); ++i) {
        if (cancelled.load())
            return {};
        if (progress)
            progress(i, pending.size());
        const Pending &p = pending[i];
        Release release{{}, {}, {}, p.product, p.url, p.size, p.date};
        if (!p.dist.isEmpty()) {
            const QString desc = QString::fromUtf8(fetch(p.dist, cancelled));
            release.name = firstMatch(desc, "<title>([^<]+)</title>");
            release.version = firstMatch(desc, "<key>VERSION</key>\\s*<string>([^<]+)</string>");
            release.build = firstMatch(desc, "<key>BUILD</key>\\s*<string>([^<]+)</string>");
        }
        if (release.name.isEmpty())
            release.name = QStringLiteral("macOS");
        releases.append(release);
    }

    // Newest first; within a date, the higher version.
    std::sort(releases.begin(), releases.end(), [](const Release &a, const Release &b) {
        if (a.date != b.date)
            return a.date > b.date;
        return a.version > b.version;
    });
    return releases;
}

Outcome download(const Release &release, const QString &destDir,
                 const std::atomic_bool &cancelled, const Progress &progress) {
    Outcome outcome;
    // A version-named subfolder with the canonical file name: the install
    // tooling looks for InstallAssistant.pkg exactly, and two versions never
    // land on the same file (which would ruin a resume).
    const QString folder = destDir + "/" + release.name + " " + release.version;
    QDir().mkpath(folder);
    const QString dest = folder + "/InstallAssistant.pkg";

    // curl writes the file; we watch it grow for the progress bar, and resume
    // (-C -) if a partial file from a stopped run is already there.
    QProcess curl;
    curl.start("curl", {"-sSL", "--fail", "-C", "-", "-A", "gcp-usb-tools",
                        "-o", dest, release.url});
    if (!curl.waitForStarted(15000)) {
        outcome.error = QObject::tr("Could not start the download");
        return outcome;
    }
    QFileInfo info(dest);
    while (!curl.waitForFinished(300)) {
        if (cancelled.load()) {
            curl.kill();
            curl.waitForFinished(2000);
            return outcome;        // a partial file is left for a later resume
        }
        info.refresh();
        if (progress)
            progress(info.size(), release.size);
    }
    if (curl.exitStatus() != QProcess::NormalExit || curl.exitCode() != 0) {
        outcome.error = QObject::tr("The download did not finish. Check the connection and try again.");
        return outcome;
    }
    // A full installer is many gigabytes; a tiny file means an error page.
    info.refresh();
    if (info.size() < 1000000000) {
        outcome.error = QObject::tr("The downloaded file is too small to be a macOS installer.");
        return outcome;
    }
    if (progress)
        progress(info.size(), info.size());
    outcome.ok = true;
    outcome.path = dest;
    return outcome;
}

} // namespace MacosDownload
