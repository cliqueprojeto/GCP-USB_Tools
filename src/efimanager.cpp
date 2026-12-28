#include "efimanager.h"
#include "efisnapshot.h"
#include <QStorageInfo>

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

#include "opencore.h"

EfiManager::EfiManager(FilePicker *picker, QObject *parent) : QObject(parent), m_picker(picker) {
    if (m_picker)
        connect(m_picker, &FilePicker::picked, this, &EfiManager::picked);
}

bool EfiManager::open(const QString &path) {
    const QString efi = OpenCore::resolveEfi(path);
    if (efi.isEmpty()) {
        report(false, {}, tr("No OpenCore EFI here: OC/config.plist was not found in %1").arg(path));
        return false;
    }
    m_efi = efi;
    reload();
    report(true, tr("Opened %1").arg(efi), {});
    return true;
}

void EfiManager::close() {
    m_efi.clear();
    reload();
}

void EfiManager::reload() {
    QString error;
    m_kexts = m_efi.isEmpty() ? QVariantList() : OpenCore::kexts(m_efi, &error);
    m_bootArgs = m_efi.isEmpty() ? QString() : OpenCore::bootArgs(m_efi);
    m_product = m_efi.isEmpty() ? QString() : OpenCore::productName(m_efi);
    m_backups = m_efi.isEmpty() ? QStringList() : OpenCore::backups(m_efi);
    m_problems = m_efi.isEmpty() ? QVariantList() : OpenCore::diagnose(m_efi);
    emit changed();
}

QVariantList EfiManager::problems() const {
    // Worded here, at the moment they're shown, so a language switch rewords them.
    QVariantList worded;
    for (const QVariant &value : m_problems) {
        QVariantMap problem = value.toMap();
        const QString kind = problem.value("kind").toString(), item = problem.value("item").toString();
        QString text;
        if (kind == "missing-kext")
            text = tr("%1 is listed in config.plist but is not in OC/Kexts").arg(item);
        else if (kind == "unlisted-kext")
            text = tr("%1 is in OC/Kexts but config.plist does not load it").arg(item);
        else if (kind == "plugin-order")
            text = tr("%1 loads before the kext that contains it").arg(item);
        else if (kind == "missing-driver")
            text = tr("The driver %1 is enabled but missing from OC/Drivers").arg(item);
        else if (kind == "missing-acpi")
            text = tr("The table %1 is enabled but missing from OC/ACPI").arg(item);
        else
            text = tr("config.plist could not be read: %1").arg(item);
        problem.insert("text", text);
        worded << problem;
    }
    return worded;
}

void EfiManager::chooseFolder() {
    if (!m_picker)
        return;
    FilePicker::Request request;
    request.purpose = "efiFolder";
    request.title = tr("Choose an EFI folder or a mounted EFI partition");
    request.directory = true;
    request.startFolder = QFileInfo::exists("/run/media/" + qEnvironmentVariable("USER"))
                              ? "/run/media/" + qEnvironmentVariable("USER") : QDir::homePath();
    m_picker->pick(request);
}

void EfiManager::chooseKext() {
    if (!m_picker || m_efi.isEmpty())
        return;
    FilePicker::Request request;
    request.purpose = "kext";
    request.title = tr("Choose a .kext folder to add");
    request.directory = true;
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    m_picker->pick(request);
}

void EfiManager::chooseSnapshot(bool restore) {
    if (!m_picker || m_efi.isEmpty())
        return;
    m_snapshotTarget = m_efi;
    m_snapshotDevice = QStorageInfo(m_efi).device();
    FilePicker::Request request;
    request.purpose = restore ? "restoreEfi" : "saveEfi";
    request.title = restore ? tr("Select a Backup-EFI folder") : tr("Choose where to save the full EFI");
    request.directory = true;
    request.startFolder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_picker->pick(request);
}

void EfiManager::confirmSnapshot(const QString &backup, const QString &target) {
    if (target.isEmpty() || target != m_efi || target != m_snapshotTarget
        || m_snapshotDevice.isEmpty() || QStorageInfo(target).device() != m_snapshotDevice) {
        report(false, {}, tr("The destination changed. Reopen the EFI."));
        return;
    }
    m_snapshotTarget.clear();
    const auto result = EfiSnapshot::restore(backup, target);
    reload();
    report(result.error.isEmpty(), tr("EFI restored. Previous folder: %1").arg(result.path), result.error);
}

void EfiManager::picked(const QString &purpose, const QUrl &url) {
    if (purpose == "saveEfi" || purpose == "restoreEfi") {
        if (url.toLocalFile().isEmpty() || m_efi.isEmpty() || m_efi != m_snapshotTarget)
            return;
        if (purpose == "restoreEfi") {
            emit confirmRestore(url.toLocalFile(), m_efi);
        } else {
            const auto result = EfiSnapshot::save(m_efi, url.toLocalFile());
            report(result.error.isEmpty(), tr("Verified backup: %1").arg(result.path), result.error);
        }
    } else if (purpose == "efiFolder")
        open(url.toLocalFile());
    else if (purpose == "kext")
        addKext(url.toLocalFile());
}

bool EfiManager::addKext(const QString &path) {
    QString error;
    const bool ok = OpenCore::addKext(m_efi, path, &error);
    reload();
    report(ok, tr("%1 added. It loads right after the kexts it depends on.").arg(QFileInfo(path).fileName()), error);
    return ok;
}

void EfiManager::setKextEnabled(int index, bool enabled) {
    QString error;
    const bool ok = OpenCore::setKextEnabled(m_efi, index, enabled, &error);
    reload();
    report(ok, enabled ? tr("Kext enabled") : tr("Kext disabled"), error);
}

void EfiManager::moveKext(int index, int delta) {
    QString error;
    const bool ok = OpenCore::moveKext(m_efi, index, delta, &error);
    reload();
    if (!ok && !error.isEmpty())
        report(false, {}, error);
}

void EfiManager::removeKext(int index) {
    QString error;
    const QString name = m_kexts.value(index).toMap().value("name").toString();
    const bool ok = OpenCore::removeKext(m_efi, index, &error);
    reload();
    report(ok, tr("%1 removed. Its folder was kept in OC/Kexts-removed.").arg(name), error);
}

void EfiManager::saveBootArgs(const QString &args) {
    QString error;
    const bool ok = OpenCore::setBootArgs(m_efi, args, &error);
    reload();
    report(ok, tr("Boot arguments saved"), error);
}

void EfiManager::restoreBackup(const QString &name) {
    QString error;
    const bool ok = OpenCore::restoreBackup(m_efi, name, &error);
    reload();
    report(ok, tr("config.plist restored from %1").arg(name), error);
}

void EfiManager::report(bool ok, const QString &success, const QString &error) {
    m_messageIsError = !ok;
    m_message = ok ? success : (error.isEmpty() ? tr("The change could not be made") : error);
    emit messageChanged();
}
