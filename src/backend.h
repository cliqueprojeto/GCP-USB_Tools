#pragma once

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "filepicker.h"

// Drives, the chosen image, and the long operations on them. Anything that
// writes to a drive runs in the root helper (helper.h) through pkexec; this
// object only reads lsblk, follows the helper's progress, and reports.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList drives READ drives NOTIFY drivesChanged)
    Q_PROPERTY(QVariantList efiPartitions READ efiPartitions NOTIFY drivesChanged)
    Q_PROPERTY(bool showInternal READ showInternal WRITE setShowInternal NOTIFY drivesChanged)
    Q_PROPERTY(int driveIndex READ driveIndex WRITE setDriveIndex NOTIFY driveChanged)
    Q_PROPERTY(QVariantMap drive READ drive NOTIFY driveChanged)
    Q_PROPERTY(QVariantMap image READ image NOTIFY imageChanged)
    Q_PROPERTY(bool windowsMode READ windowsMode WRITE setWindowsMode NOTIFY imageChanged)
    Q_PROPERTY(QString imageHash READ imageHash NOTIFY hashChanged)
    Q_PROPERTY(bool hashing READ hashing NOTIFY hashChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY stateChanged)
    Q_PROPERTY(qint64 bytesDone READ bytesDone NOTIFY stateChanged)
    Q_PROPERTY(double speed READ speed NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString operation READ operation NOTIFY stateChanged)
    Q_PROPERTY(int outcome READ outcome NOTIFY stateChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY stateChanged)
    Q_PROPERTY(QString macEfi READ macEfi NOTIFY macChanged)
    Q_PROPERTY(QString macRecovery READ macRecovery NOTIFY macChanged)
    Q_PROPERTY(QString macOffline READ macOffline NOTIFY macChanged)

public:
    // outcome after an operation: none yet, succeeded, failed, cancelled.
    enum Outcome { None, Succeeded, Failed, Cancelled };
    Q_ENUM(Outcome)

    // live: read the real drives and follow udev; tests pass false and feed applyLsblk.
    explicit Backend(FilePicker *picker = nullptr, bool live = true, QObject *parent = nullptr);

    QVariantList drives() const;
    QVariantList efiPartitions() const;
    bool showInternal() const { return m_showInternal; }
    void setShowInternal(bool show);
    int driveIndex() const { return m_driveIndex; }
    void setDriveIndex(int index);
    QVariantMap drive() const;
    QVariantMap image() const { return m_image; }
    bool windowsMode() const { return m_windowsMode; }
    void setWindowsMode(bool on);
    QString imageHash() const { return m_hash; }
    bool hashing() const { return m_hashing; }
    bool busy() const { return m_process != nullptr; }
    double progress() const { return m_progress; }
    qint64 bytesDone() const { return m_bytes; }
    double speed() const { return m_speed; }
    QString status() const;
    QString operation() const { return m_operation; }
    int outcome() const { return m_outcome; }
    QString detail() const { return m_detail; }
    QString macEfi() const { return m_macEfi; }
    QString macRecovery() const { return m_macRecovery; }
    QString macOffline() const { return m_macOffline; }

    // What lsblk printed; public so tests can feed a machine of their own.
    void applyLsblk(const QByteArray &json);
    // The command that runs the helper as root; tests point it at a fake.
    void setLauncher(const QStringList &launcher) { m_launcher = launcher; }
    void setImagePath(const QString &path);
    void setMacFolder(const QString &purpose, const QString &path);

    Q_INVOKABLE void refreshDrives();
    Q_INVOKABLE void chooseImage();
    Q_INVOKABLE void chooseFolder(const QString &purpose);
    Q_INVOKABLE void chooseBackupTarget();
    Q_INVOKABLE void computeHash();
    Q_INVOKABLE void writeImage(bool verify);
    Q_INVOKABLE void formatDrive(const QString &table, const QString &fs, const QString &label);
    Q_INVOKABLE void createMacUsb();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void eject();
    Q_INVOKABLE void mountPartition(const QString &path);
    Q_INVOKABLE void unmountPartition(const QString &path);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void dismissOutcome();
    Q_INVOKABLE QString formatSize(qint64 bytes) const;

signals:
    void drivesChanged();
    void driveChanged();
    void imageChanged();
    void hashChanged();
    void stateChanged();
    void macChanged();
    void notice(const QString &message);
    // A mounted EFI partition, for the EFI page to open.
    void efiMounted(const QString &mountpoint);

private:
    void reselect();
    void runHelper(const QString &operation, const QStringList &arguments);
    void readHelper();
    void helperFinished(int exitCode);
    void picked(const QString &purpose, const QUrl &url);
    void runUdisks(const QStringList &arguments, const QString &efiPath = {});
    QString owner() const;

    QPointer<FilePicker> m_picker;
    bool m_live = true;
    QFileSystemWatcher m_watcher;
    QTimer m_refreshSoon;
    QVariantList m_allDrives;
    bool m_showInternal = false;
    int m_driveIndex = -1;
    QString m_drivePath;
    QVariantMap m_image;
    bool m_windowsMode = false;
    QString m_hash;
    bool m_hashing = false;
    QStringList m_launcher;
    QProcess *m_process = nullptr;
    QByteArray m_buffer;
    QString m_operation;
    QString m_stage;
    double m_progress = 0;
    qint64 m_bytes = 0;
    double m_speed = 0;
    QElapsedTimer m_clock;
    int m_outcome = None;
    QString m_detail;
    QString m_error;
    bool m_done = false;
    QString m_macEfi, m_macRecovery, m_macOffline;
};
