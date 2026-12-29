#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>

#include "filepicker.h"

// The EFI & Kexts page: one OpenCore EFI folder at a time, read from disk
// after every change so what the window shows is what is on the partition.
class EfiManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString efi READ efi NOTIFY changed)
    Q_PROPERTY(QVariantList kexts READ kexts NOTIFY changed)
    Q_PROPERTY(QString bootArgs READ bootArgs NOTIFY changed)
    Q_PROPERTY(QString product READ product NOTIFY changed)
    Q_PROPERTY(QStringList backups READ backups NOTIFY changed)
    Q_PROPERTY(QVariantList problems READ problems NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY messageChanged)

public:
    explicit EfiManager(FilePicker *picker = nullptr, QObject *parent = nullptr);

    QString efi() const { return m_efi; }
    QVariantList kexts() const { return m_kexts; }
    QString bootArgs() const { return m_bootArgs; }
    QString product() const { return m_product; }
    QStringList backups() const { return m_backups; }
    QVariantList problems() const;
    QString message() const { return m_message; }
    bool messageIsError() const { return m_messageIsError; }

    Q_INVOKABLE bool open(const QString &path);
    Q_INVOKABLE void chooseFolder();
    Q_INVOKABLE void chooseSnapshot(bool restore);
    Q_INVOKABLE void confirmSnapshot(const QString &backup, const QString &target);
    Q_INVOKABLE void chooseKext();
    Q_INVOKABLE bool addKext(const QString &path);
    Q_INVOKABLE void setKextEnabled(int index, bool enabled);
    Q_INVOKABLE void moveKext(int index, int delta);
    Q_INVOKABLE void removeKext(int index);
    Q_INVOKABLE void saveBootArgs(const QString &args);
    Q_INVOKABLE void restoreBackup(const QString &name);
    Q_INVOKABLE void reload();
    Q_INVOKABLE void close();

signals:
    void changed();
    void confirmRestore(const QString &backup, const QString &destination);
    void messageChanged();

private:
    void picked(const QString &purpose, const QUrl &url);
    void report(bool ok, const QString &success, const QString &error);

    QPointer<FilePicker> m_picker;
    QString m_efi;
    QString m_snapshotTarget;
    QByteArray m_snapshotDevice;
    QVariantList m_kexts;
    QString m_bootArgs;
    QString m_product;
    QStringList m_backups;
    QVariantList m_problems;
    QString m_message;
    bool m_messageIsError = false;
};
