#pragma once

#include <QObject>
#include <QString>

// Keeps the app up to date from its GitHub releases. On launch it asks GitHub
// for the latest release; if it is newer than this build, the window shows a
// banner. One tap then downloads the release tarball, checks its SHA-256, and
// runs the tarball's own installer over the current install — no uninstall, and
// the open copy keeps working until the user restarts into the new one. Every
// network and disk step runs off the GUI thread and reports back here.
class Updater : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(int state READ state NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool manual READ manual NOTIFY changed)

public:
    // Idle: nothing to show. Checking: asking GitHub. Available: a newer
    // release exists. UpToDate: this is the newest. Downloading: fetching and
    // installing it. Ready: installed, waiting for a restart. Failed: see error.
    enum State { Idle, Checking, Available, UpToDate, Downloading, Ready, Failed };
    Q_ENUM(State)

    explicit Updater(const QString &currentVersion, QObject *parent = nullptr);

    QString currentVersion() const { return m_current; }
    QString latestVersion() const { return m_latest; }
    QString notes() const { return m_notes; }
    int state() const { return m_state; }
    double progress() const { return m_progress; }
    QString error() const { return m_error; }
    // Whether the running check/attempt was started by the user (a button), so
    // the window can stay quiet about a silent startup check that finds nothing.
    bool manual() const { return m_manual; }

    // The GitHub "latest release" endpoint; tests point it at a file:// URL.
    void setApiUrl(const QString &url) { m_apiUrl = url; }

    // What a GitHub "latest release" reply carries, for us.
    struct Latest {
        QString version;   // the tag, without a leading "v"
        QString notes;     // the release body (what's new)
        QString tarUrl;    // the …-linux-x86_64.tar.gz asset
        QString shaUrl;    // its .sha256 asset
        qint64 tarSize = 0;
    };
    // Pulls the fields above out of GitHub's JSON. Returns an empty version for
    // a draft, a pre-release, or anything it can't read. Pure, so tests cover it.
    static Latest parseLatest(const QByteArray &json);
    // Is candidate a newer version than current? Compares 1.2.3-style numbers
    // field by field; a leading "v" and any -suffix are ignored.
    static bool isNewer(const QString &current, const QString &candidate);

    // Checks now, as the user asked (surfaces "you're up to date" and errors).
    Q_INVOKABLE void check() { startCheck(true); }
    // The quiet check on launch: only a found update is surfaced.
    void checkOnStartup() { startCheck(false); }
    // Downloads the pending release, verifies it, and installs it over this one.
    Q_INVOKABLE void downloadAndApply();
    // Launches the freshly installed binary and quits this one.
    Q_INVOKABLE void restart();
    // Hides the banner and forgets the pending update until the next check.
    Q_INVOKABLE void dismiss();

    // Look-harness only: pretend a newer release was found, with no network.
    void injectAvailable(const QString &version);

signals:
    void changed();

private:
    void startCheck(bool manual);
    void set(int state);

    QString m_current, m_latest, m_notes, m_error;
    QString m_tarUrl, m_shaUrl;
    qint64 m_tarSize = 0;
    QString m_apiUrl;
    int m_state = Idle;
    double m_progress = 0;
    bool m_manual = false;
    bool m_busy = false;
};
