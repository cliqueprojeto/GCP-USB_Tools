#include "updater.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QThread>

#include <functional>
#include <memory>

namespace {

// This app's releases. releases/latest skips drafts and pre-releases for us.
const QString kDefaultApi = QStringLiteral(
    "https://api.github.com/repos/cliqueprojeto/GCP-USB_Tools/releases/latest");

// Curl a URL into memory, with a generic User-Agent so nothing of the user's is
// sent. Works for https:// and, in tests, file://. Empty on any error.
QByteArray httpGet(const QString &url) {
    QProcess curl;
    curl.start("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools", url});
    if (!curl.waitForStarted(10000) || !curl.waitForFinished(60000))
        return {};
    if (curl.exitStatus() != QProcess::NormalExit || curl.exitCode() != 0)
        return {};
    return curl.readAllStandardOutput();
}

// Curl a URL into a file, reporting how far along it is against expectedSize.
bool downloadFile(const QString &url, const QString &dest, qint64 expectedSize,
                  const std::function<void(double)> &progress) {
    QProcess curl;
    curl.start("curl", {"-sSL", "--fail", "-A", "gcp-usb-tools", "-o", dest, url});
    if (!curl.waitForStarted(15000))
        return false;
    QFileInfo info(dest);
    while (!curl.waitForFinished(200)) {
        info.refresh();
        if (progress && expectedSize > 0)
            progress(qBound(0.0, double(info.size()) / double(expectedSize), 0.98));
    }
    return curl.exitStatus() == QProcess::NormalExit && curl.exitCode() == 0;
}

QString sha256Of(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

// Downloads the tarball and its checksum, verifies it, unpacks it, and runs the
// tarball's own instalar.sh (quietly, so it replaces the files without opening a
// second window). Returns an empty string on success, or a message to show.
QString performUpdate(const QString &tarUrl, const QString &shaUrl, qint64 tarSize,
                      const std::function<void(double)> &progress) {
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return QObject::tr("Could not prepare a place for the download.");
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (!tarUrl.startsWith("https://github.com/cliqueprojeto/GCP-USB_Tools/releases/download/")
        || !QRegularExpression("^sha256:[0-9a-f]{64}$").match(shaUrl).hasMatch())
        return QStringLiteral("Não foi possível autenticar o pacote da atualização.");
#ifdef Q_OS_WIN
    const auto package = tmp.filePath("setup.exe");
#else
    const auto package = tmp.filePath("update.dmg");
#endif
    if (!downloadFile(tarUrl, package, tarSize, progress)
        || QFileInfo(package).size() != tarSize || sha256Of(package) != shaUrl.mid(7))
        return QStringLiteral("Falha ao baixar ou verificar a atualização.");
#ifdef Q_OS_WIN
    if (!QProcess::startDetached(package, {"/SILENT", "/NORESTART", "/GCPUPDATE=1"}))
        return QStringLiteral("Não foi possível abrir o instalador.");
    tmp.setAutoRemove(false);
#else
    QDir appDir(QCoreApplication::applicationDirPath());
    if (!appDir.cdUp() || !appDir.cdUp() || !appDir.dirName().endsWith(".app"))
        return QStringLiteral("Instale o aplicativo em Aplicativos para atualizar.");
    const auto target = appDir.absolutePath();
    appDir.cdUp();
    QTemporaryDir stage(appDir.filePath(".gcp-update-XXXXXX"));
    if (!stage.isValid())
        return QStringLiteral("Sem permissão para atualizar nesta pasta.");
    const auto mount = tmp.filePath("mounted");
    if (QProcess::execute("/usr/bin/hdiutil", {"attach", "-readonly", "-nobrowse", "-mountpoint", mount, package}) != 0)
        return QStringLiteral("Não foi possível montar a atualização.");
    const auto next = stage.filePath("new.app");
    const auto old = stage.filePath("previous.app");
    const int copied = QProcess::execute("/usr/bin/ditto", {mount + "/GCP-USB-TOOLS.app", next});
    QProcess::execute("/usr/bin/hdiutil", {"detach", mount});
    if (copied != 0 || !QFileInfo(next + "/Contents/MacOS/gcp-usb-tools").isExecutable()
        || QProcess::execute("/usr/bin/codesign", {"--verify", "--deep", "--strict", next}) != 0)
        return QStringLiteral("Falha ao validar o aplicativo baixado.");
    if (!QDir().rename(target, old))
        return QStringLiteral("Não foi possível substituir o aplicativo.");
    if (!QDir().rename(next, target)) {
        if (!QDir().rename(old, target)) {
            stage.setAutoRemove(false);
            return QStringLiteral("Restaure o aplicativo anterior em %1").arg(old);
        }
        return QStringLiteral("A versão anterior foi restaurada.");
    }
#endif
    return {};
#else
    const QString tarPath = tmp.filePath("update.tar.gz");
    const QString shaPath = tmp.filePath("update.sha256");

    if (!downloadFile(tarUrl, tarPath, tarSize, progress))
        return QObject::tr("The download did not finish. Check the connection and try again.");

    if (shaUrl.isEmpty() || !downloadFile(shaUrl, shaPath, 0, nullptr))
        return QObject::tr("The update checksum is unavailable.");
    {
        QString expected;
        if (QFile sha(shaPath); sha.open(QIODevice::ReadOnly))
            expected = QString::fromLatin1(sha.readAll())
                           .section(QRegularExpression("\\s+"), 0, 0).trimmed().toLower();
        if (expected.isEmpty() || expected != sha256Of(tarPath))
            return QObject::tr("The downloaded file failed its integrity check. Nothing was changed.");
    }

    const QString unpack = tmp.filePath("unpacked");
    QDir().mkpath(unpack);
    QProcess tar;
    tar.start("tar", {"-xf", tarPath, "-C", unpack});
    if (!tar.waitForStarted(10000) || !tar.waitForFinished(60000)
        || tar.exitCode() != 0)
        return QObject::tr("The update package could not be opened.");

    // Find the installer the tarball ships and run it over the current install.
    QString installer;
    QDirIterator it(unpack, {"instalar.sh"}, QDir::Files, QDirIterator::Subdirectories);
    if (it.hasNext())
        installer = it.next();
    if (installer.isEmpty())
        return QObject::tr("The update package is missing its installer.");

    QProcess run;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("GCP_INSTALL_QUIET", "1");  // don't notify or launch a 2nd window
    run.setProcessEnvironment(env);
    run.setWorkingDirectory(QFileInfo(installer).absolutePath());
    run.start("bash", {installer});
    if (!run.waitForStarted(10000) || !run.waitForFinished(180000)
        || run.exitCode() != 0)
        return QObject::tr("The update could not be installed.");

    if (progress)
        progress(1.0);
    return {};
#endif
}

} // namespace

Updater::Updater(const QString &currentVersion, QObject *parent)
    : QObject(parent), m_current(currentVersion), m_apiUrl(kDefaultApi) {}

void Updater::set(int state) {
    m_state = state;
    emit changed();
}

bool Updater::isNewer(const QString &current, const QString &candidate) {
    auto fields = [](QString v) {
        v = v.trimmed();
        if (v.startsWith('v') || v.startsWith('V'))
            v = v.mid(1);
        const QString core = v.section(QRegularExpression("[-+ ]"), 0, 0);
        QList<int> nums;
        const QStringList parts = core.split('.');
        for (const QString &f : parts)
            nums << f.toInt();
        return nums;
    };
    const QList<int> a = fields(current);
    const QList<int> b = fields(candidate);
    const int n = qMax(a.size(), b.size());
    for (int i = 0; i < n; ++i) {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y)
            return y > x;
    }
    // A stable release supersedes a candidate with the same numeric version.
    return current.section('+', 0, 0).contains('-') && !candidate.section('+', 0, 0).contains('-');
}

Updater::Latest Updater::parseLatest(const QByteArray &json) {
    Latest out;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value("draft").toBool() || root.value("prerelease").toBool())
        return out;
    QString tag = root.value("tag_name").toString();
    if (tag.startsWith('v') || tag.startsWith('V'))
        tag = tag.mid(1);
    out.version = tag;
    out.notes = root.value("body").toString();
#if defined(Q_OS_WIN)
    const QString wanted = "GCP-USB-TOOLS-Windows-x64-Setup.exe";
#elif defined(Q_OS_MACOS)
#if defined(Q_PROCESSOR_ARM_64)
    const QString wanted = "GCP-USB-TOOLS-macOS-arm64.dmg";
#else
    const QString wanted = "GCP-USB-TOOLS-macOS-x86_64.dmg";
#endif
#else
    QString wanted;
    for (const auto &value : root.value("assets").toArray()) {
        const auto name = value.toObject().value("name").toString();
        if (name.endsWith(".tar.gz") && (wanted.isEmpty() || name.endsWith("-linux-x86_64.tar.gz")))
            wanted = name;
    }
#endif
    for (const QJsonValue &value : root.value("assets").toArray()) {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value("name").toString();
        const QString url = asset.value("browser_download_url").toString();
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
        if (name == wanted + ".sha256")
            out.shaUrl = url;
#endif
        if (!wanted.isEmpty() && name == wanted) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
            out.shaUrl = asset.value("digest").toString();
#endif
            out.tarUrl = url;
            out.tarSize = asset.value("size").toVariant().toLongLong();
        }
    }
    return out;
}

void Updater::startCheck(bool manual) {
    if (m_busy)
        return;
    m_busy = true;
    m_manual = manual;
    m_error.clear();
    set(Checking);
    const QString apiUrl = m_apiUrl;
    auto *thread = QThread::create([this, apiUrl, locker = std::make_shared<QEventLoopLocker>()] {
        const Latest latest = parseLatest(httpGet(apiUrl));
        QMetaObject::invokeMethod(this, [this, latest] {
            m_busy = false;
            if (latest.version.isEmpty() || (isNewer(m_current, latest.version) && latest.tarUrl.isEmpty())) {
                m_error = tr("Could not check for updates. Try again later.");
                set(Failed);
                return;
            }
            m_latest = latest.version;
            m_notes = latest.notes;
            m_tarUrl = latest.tarUrl;
            m_shaUrl = latest.shaUrl;
            m_tarSize = latest.tarSize;
            set(isNewer(m_current, m_latest) ? Available : UpToDate);
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Updater::downloadAndApply() {
    if (m_busy || m_tarUrl.isEmpty())
        return;
    m_busy = true;
    m_error.clear();
    m_progress = 0;
    set(Downloading);
    const QString tarUrl = m_tarUrl, shaUrl = m_shaUrl;
    const qint64 tarSize = m_tarSize;
    auto *thread = QThread::create([this, tarUrl, shaUrl, tarSize, locker = std::make_shared<QEventLoopLocker>()] {
        const QString error = performUpdate(tarUrl, shaUrl, tarSize, [this](double p) {
            QMetaObject::invokeMethod(this, [this, p] { m_progress = p; emit changed(); }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(this, [this, error] {
            m_busy = false;
            if (error.isEmpty()) {
                m_progress = 1;
                set(Ready);
            } else {
                m_error = error;
                set(Failed);
            }
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void Updater::restart() {
#ifdef Q_OS_MACOS
    QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
#elif !defined(Q_OS_WIN)
    const QString installed = QDir::homePath() + "/.local/opt/gcp-usb-tools/gcp-usb-tools";
    const QString exe = QFileInfo::exists(installed) ? installed
                                                     : QCoreApplication::applicationFilePath();
    QProcess::startDetached(exe, {});
#endif
    QCoreApplication::quit();
}

void Updater::dismiss() {
    m_latest.clear();
    m_tarUrl.clear();
    m_manual = false;
    set(Idle);
}

void Updater::injectAvailable(const QString &version) {
    m_latest = version;
    m_tarUrl = QStringLiteral("file:///dev/null");  // never used in the harness
    m_notes = tr("Bug fixes and small improvements.");
    m_manual = false;
    set(Available);
}
