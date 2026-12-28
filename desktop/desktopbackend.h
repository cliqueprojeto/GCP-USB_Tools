// The backend behind the premium QML UI on macOS and Windows. It mirrors the
// property and invokable surface of the Linux Backend (src/backend.h) so every
// QML page is shared unchanged, but it drives the drives with the native code
// in DesktopStorage (diskutil/IOKit on macOS, PowerShell on Windows) and the
// cross-platform OpenCore, hackintosh, macOS-download and password modules.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>

#include "filepicker.h"
#include "operations.h"
#include "storage.h"

class DesktopBackend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList drives READ drives NOTIFY drivesChanged)
    Q_PROPERTY(QVariantList efiPartitions READ efiPartitions NOTIFY drivesChanged)
    Q_PROPERTY(QVariantList mountedImages READ mountedImages NOTIFY mountedImagesChanged)
    Q_PROPERTY(QVariantList sourceDrives READ sourceDrives NOTIFY drivesChanged)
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
    Q_PROPERTY(int remaining READ remaining NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap windowsOptions READ windowsOptions WRITE setWindowsOptions NOTIFY windowsOptionsChanged)
    Q_PROPERTY(QVariantList wingetCatalog READ wingetCatalog CONSTANT)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString operation READ operation NOTIFY stateChanged)
    Q_PROPERTY(int outcome READ outcome NOTIFY stateChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY stateChanged)
    Q_PROPERTY(QString macEfi READ macEfi NOTIFY macChanged)
    Q_PROPERTY(QString macRecovery READ macRecovery NOTIFY macChanged)
    Q_PROPERTY(QString macOffline READ macOffline NOTIFY macChanged)
    Q_PROPERTY(QVariantList reports READ reports NOTIFY reportsChanged)
    Q_PROPERTY(QVariantMap hackReport READ hackReport NOTIFY hackReportChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY hackReportChanged)
    Q_PROPERTY(QVariantMap efiResult READ efiResult NOTIFY efiResultChanged)
    Q_PROPERTY(QVariantList macosReleases READ macosReleases NOTIFY macosReleasesChanged)
    Q_PROPERTY(bool macosListing READ macosListing NOTIFY macosReleasesChanged)
    Q_PROPERTY(QVariantMap passwordFile READ passwordFile NOTIFY passwordChanged)
    Q_PROPERTY(QString recoveredPassword READ recoveredPassword NOTIFY passwordChanged)
    Q_PROPERTY(bool passwordToolsReady READ passwordToolsReady NOTIFY passwordChanged)

public:
    enum Outcome { None, Succeeded, Failed, Cancelled };
    Q_ENUM(Outcome)

    explicit DesktopBackend(FilePicker *picker = nullptr, QObject *parent = nullptr);

    QVariantList drives() const;
    QVariantList efiPartitions() const { return m_efiPartitions; }
    QVariantList mountedImages() const { return m_mountedImages; }
    QVariantList sourceDrives() const { return m_allDrives; }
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
    bool busy() const { return m_busy; }
    double progress() const { return m_progress; }
    qint64 bytesDone() const { return m_bytes; }
    double speed() const { return m_speed; }
    int remaining() const { return m_remaining; }
    QVariantMap windowsOptions() const { return m_windowsOptions; }
    void setWindowsOptions(const QVariantMap &options);
    static QVariantList wingetCatalog();
    QString status() const;
    QString operation() const { return m_operation; }
    int outcome() const { return m_outcome; }
    QString detail() const { return m_detail; }
    QString macEfi() const { return m_macEfi; }
    QString macRecovery() const { return m_macRecovery; }
    QString macOffline() const { return m_macOffline; }
    QVariantList reports() const { return m_reports; }
    QVariantMap hackReport() const { return m_hackReport; }
    bool scanning() const { return m_scanning; }
    QVariantMap efiResult() const { return m_efiResult; }
    QVariantList macosReleases() const { return m_macosReleases; }
    bool macosListing() const { return m_macosListing; }
    QVariantMap passwordFile() const { return m_passwordFile; }
    QString recoveredPassword() const { return m_recoveredPassword; }
    bool passwordToolsReady() const;

    void setImagePath(const QString &path);
    void setMacFolder(const QString &purpose, const QString &path);
    void setPasswordFileFrom(const QString &path);

    Q_INVOKABLE void refreshDrives();
    Q_INVOKABLE void chooseImage();
    Q_INVOKABLE QVariantList localInstallers(const QString &family) const;
    Q_INVOKABLE void selectInstaller(const QString &family, const QString &path);
    Q_INVOKABLE void chooseFolder(const QString &purpose);
    Q_INVOKABLE void chooseBackupTarget();
    Q_INVOKABLE void mountImage();
    Q_INVOKABLE void unmountImage(const QString &loop);
    Q_INVOKABLE void refreshMountedImages();
    Q_INVOKABLE void chooseExtractTarget();
    Q_INVOKABLE void repairDrive();
    Q_INVOKABLE void surfaceScan();
    Q_INVOKABLE void chooseRecoverTarget();
    Q_INVOKABLE void installTools();
    Q_INVOKABLE void scanHardware();
    Q_INVOKABLE void chooseEfiTarget();
    Q_INVOKABLE void buildEfi(const QString &dir);
    Q_INVOKABLE void listMacos();
    Q_INVOKABLE void chooseMacosTarget(const QString &product);
    Q_INVOKABLE void choosePasswordFile();
    Q_INVOKABLE void recoverPassword(const QString &hintWords);
    Q_INVOKABLE void chooseUnlockTarget();
    Q_INVOKABLE void unlockFile(const QString &outPath);
    Q_INVOKABLE void cloneDrive(const QString &sourcePath, const QString &targetPath, bool verify);
    Q_INVOKABLE void computeHash();
    Q_INVOKABLE void writeImage(bool verify);
    Q_INVOKABLE void formatDrive(const QString &table, const QString &fs, const QString &label);
    Q_INVOKABLE void createMacUsb();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void eject();
    Q_INVOKABLE void mountPartition(const QString &path);
    Q_INVOKABLE void openOpenCoreEfi();
    Q_INVOKABLE void mountAndOpen(const QString &path);
    Q_INVOKABLE void unmountPartition(const QString &path);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void dismissOutcome();
    Q_INVOKABLE QString formatSize(qint64 bytes) const;

signals:
    void drivesChanged();
    void driveChanged();
    void imageChanged();
    void mountedImagesChanged();
    void reportsChanged();
    void passwordChanged();
    void hackReportChanged();
    void efiResultChanged();
    void macosReleasesChanged();
    void windowsOptionsChanged();
    void hashChanged();
    void stateChanged();
    void macChanged();
    void notice(const QString &message);
    void efiMounted(const QString &mountpoint);

private:
    void applyDisks(const QList<DesktopStorage::Disk> &disks, const QVariantList &efiPartitions);
    const DesktopStorage::Disk *diskForPath(const QString &path) const;
    DesktopStorage::Job buildJob(const QString &action, const QString &file = {},
                                 const QString &format = {}, const QString &sourcePath = {});
    void downloadMacos(const QString &product, const QString &dir);
    void picked(const QString &purpose, const QUrl &url);
    void extractTo(const QString &folder);
    // Runs a job off the GUI thread, reporting through the shared status bar.
    void runJob(const QString &operation, const QString &stage,
                std::function<QString(const std::atomic_bool &, std::function<void(qint64, qint64)>)> work,
                std::function<void()> after = {});
    void jobProgress(qint64 done, qint64 total);

    QPointer<FilePicker> m_picker;
    QList<DesktopStorage::Disk> m_diskList;
    QVariantList m_allDrives;
    QVariantList m_efiPartitions;
    QString m_openAfterRefresh;
    quint64 m_refreshId = 0;
    bool m_showInternal = false;
    int m_driveIndex = -1;
    QString m_drivePath;
    QVariantMap m_image;
    bool m_windowsMode = false;
    QString m_hash;
    bool m_hashing = false;
    bool m_busy = false;
    QString m_operation, m_stage, m_detail, m_error;
    double m_progress = -1;
    qint64 m_bytes = 0;
    double m_speed = 0;
    int m_remaining = -1;
    int m_outcome = None;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QElapsedTimer m_clock;
    QVariantList m_mountedImages;
    QVariantList m_reports;
    QVariantMap m_passwordFile;
    QString m_recoveredPassword;
    QVariantMap m_hackReport;
    bool m_scanning = false;
    QVariantMap m_efiResult;
    QVariantList m_macosReleases;
    bool m_macosListing = false;
    QVariantList m_macosCache;
    QString m_pendingMacProduct;
    QVariantMap m_windowsOptions;
    QString m_macEfi, m_macRecovery, m_macOffline;
};
