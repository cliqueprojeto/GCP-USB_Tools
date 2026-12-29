#pragma once

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>

#include <atomic>
#include <functional>
#include <memory>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "filepicker.h"
#include "macosdownload.h"
#include "passwordtools.h"
#include "hwscan.h"
#include "hackmatch.h"

// Drives, the chosen image, and the long operations on them. Anything that
// writes to a drive runs in the root helper (helper.h) through pkexec; this
// object only reads lsblk, follows the helper's progress, and reports.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList drives READ drives NOTIFY drivesChanged)
    Q_PROPERTY(QVariantList efiPartitions READ efiPartitions NOTIFY drivesChanged)
    // Every whole disk, the system's included: what can be cloned or backed up.
    // Images mounted on this computer: [{loop, image, name, mountpoints}].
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
    // Seconds left at the current speed, -1 while it can't be told yet.
    Q_PROPERTY(int remaining READ remaining NOTIFY stateChanged)
    // Answers for Windows Setup (see unattend.h), edited on the Write page.
    Q_PROPERTY(QVariantMap windowsOptions READ windowsOptions WRITE setWindowsOptions NOTIFY windowsOptionsChanged)
    // Apps winget can install at the first sign-in: {id, name}.
    Q_PROPERTY(QVariantList wingetCatalog READ wingetCatalog CONSTANT)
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
    bool busy() const { return m_process != nullptr || m_localJob; }
    QVariantList mountedImages() const { return m_mountedImages; }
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

    // What lsblk printed; public so tests can feed a machine of their own.
    void applyLsblk(const QByteArray &json);
    // The command that runs the helper as root; tests point it at a fake.
    void setLauncher(const QStringList &launcher) { m_launcher = launcher; }
    void setImagePath(const QString &path);
    void setMacFolder(const QString &purpose, const QString &path);

    Q_INVOKABLE void refreshDrives();
    Q_INVOKABLE void chooseImage();
    Q_INVOKABLE QVariantList localInstallers(const QString &family) const;
    Q_INVOKABLE void selectInstaller(const QString &family, const QString &path);
    Q_INVOKABLE void chooseFolder(const QString &purpose);
    Q_INVOKABLE void chooseBackupTarget();
    // The chosen image, mounted read-only and opened in Files.
    Q_INVOKABLE void mountImage();
    Q_INVOKABLE void unmountImage(const QString &loop);
    Q_INVOKABLE void refreshMountedImages();
    // Asks for a folder, then copies everything in the image into it
    // (or, for a compressed image, decompresses it there as .img).
    Q_INVOKABLE void chooseExtractTarget();
    // Checks and repairs every file system on the selected drive.
    Q_INVOKABLE void repairDrive();
    // Reads every sector to find unreadable ones (a health check).
    Q_INVOKABLE void surfaceScan();
    // Asks for a folder on another disk, then recovers deleted/lost files into it.
    Q_INVOKABLE void chooseRecoverTarget();
    // Installs the free repair/recovery tools (testdisk, john) if missing.
    Q_INVOKABLE void installTools();
    // One REPORT/FOUND line per partition or found-file count, as it runs.
    Q_PROPERTY(QVariantList reports READ reports NOTIFY reportsChanged)
    QVariantList reports() const { return m_reports; }

    // Hackintosh: reads this computer's hardware and reports compatibility.
    Q_PROPERTY(QVariantMap hackReport READ hackReport NOTIFY hackReportChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY hackReportChanged)
    QVariantMap hackReport() const { return m_hackReport; }
    bool scanning() const { return m_scanning; }
    Q_INVOKABLE void scanHardware();
    // Downloads OpenCore and the kexts and writes a ready EFI folder for the
    // scanned machine. efiResult carries the result (path, manual kexts, notes).
    Q_PROPERTY(QVariantMap efiResult READ efiResult NOTIFY efiResultChanged)
    QVariantMap efiResult() const { return m_efiResult; }
    Q_INVOKABLE void chooseEfiTarget();
    Q_INVOKABLE void buildEfi(const QString &dir);

    // Downloading a full macOS installer from Apple's catalog.
    Q_PROPERTY(QVariantList macosReleases READ macosReleases NOTIFY macosReleasesChanged)
    Q_PROPERTY(bool macosListing READ macosListing NOTIFY macosReleasesChanged)
    QVariantList macosReleases() const { return m_macosReleases; }
    bool macosListing() const { return m_macosListing; }
    Q_INVOKABLE void listMacos();
    Q_INVOKABLE void chooseMacosTarget(const QString &product);
    void downloadMacos(const QString &product, const QString &dir);
    void injectSampleMacos();  // look harness only

    // Password recovery for the user's own locked file (see passwordtools.h).
    Q_PROPERTY(QVariantMap passwordFile READ passwordFile NOTIFY passwordChanged)
    Q_PROPERTY(QString recoveredPassword READ recoveredPassword NOTIFY passwordChanged)
    Q_PROPERTY(bool passwordToolsReady READ passwordToolsReady NOTIFY passwordChanged)
    QVariantMap passwordFile() const { return m_passwordFile; }
    QString recoveredPassword() const { return m_recoveredPassword; }
    bool passwordToolsReady() const { return PasswordTools::available(); }
    Q_INVOKABLE void choosePasswordFile();
    Q_INVOKABLE void recoverPassword(const QString &hintWords);
    Q_INVOKABLE void chooseUnlockTarget();
    Q_INVOKABLE void unlockFile(const QString &outPath);
    void setPasswordFile(const QString &path);

    // Clones one whole disk onto another, internal or external; the running
    // system's disk may be the source, never the destination.
    Q_INVOKABLE void cloneDrive(const QString &sourcePath, const QString &targetPath, bool verify);
    Q_INVOKABLE void computeHash();
    Q_INVOKABLE void writeImage(bool verify);
    Q_INVOKABLE void formatDrive(const QString &table, const QString &fs, const QString &label);
    Q_INVOKABLE void createMacUsb();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void eject();
    Q_INVOKABLE void mountPartition(const QString &path);
    // Finds the EFI system partition that holds an OpenCore EFI (the non-system
    // disks first, since a hackintosh EFI lives beside macOS, not on this
    // system), mounts it if needed, and opens it in the EFI page.
    Q_INVOKABLE void openOpenCoreEfi();
    // Mounts a partition as the user and opens it in Files.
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
    // A mounted EFI partition, for the EFI page to open.
    void efiMounted(const QString &mountpoint);

private:
    void reselect();
    void runHelper(const QString &operation, const QStringList &arguments);
    void readHelper();
    void helperFinished(int exitCode);
    void picked(const QString &purpose, const QUrl &url);
    void runUdisks(const QStringList &arguments, const QString &efiPath = {});
    // Mounts paths[index], opens it if it holds an OpenCore EFI, else goes on
    // to the next; used by openOpenCoreEfi() to try the candidates in turn.
    void tryMountForOpenCore(const QStringList &paths, int index);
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
    int m_remaining = -1;
    bool m_localJob = false;
    std::shared_ptr<std::atomic_bool> m_cancelLocal;
    QVariantList m_mountedImages;
    QVariantList m_reports;
    QVariantMap m_passwordFile;
    QString m_recoveredPassword;
    QVariantMap m_hackReport;
    QVariantMap m_efiResult;
    QVariantList m_macosReleases;
    bool m_macosListing = false;
    QList<MacosDownload::Release> m_macosCache;
    QString m_pendingMacProduct;
    bool m_scanning = false;
    void runLocal(const QString &operation, const QString &stage, std::function<QString(const std::atomic_bool &, std::function<void(qint64, qint64)>)> work,
                  std::function<void()> after = {});
    void localProgress(qint64 done, qint64 total);
    void extractTo(const QString &folder);
    QVariantMap m_windowsOptions;
    QPointer<QProcess> m_lister;
    QElapsedTimer m_clock;
    int m_outcome = None;
    QString m_detail;
    QString m_error;
    bool m_done = false;
    QString m_macEfi, m_macRecovery, m_macOffline;
};
