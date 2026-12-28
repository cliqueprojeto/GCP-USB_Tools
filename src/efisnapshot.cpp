#include "efisnapshot.h"
#include "opencore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QUuid>

namespace EfiSnapshot {
namespace {
QString suffix() {
    return QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

bool overlaps(const QString &a, const QString &b) {
    return a.isEmpty() || b.isEmpty() || (a + "/").startsWith(b + "/", Qt::CaseInsensitive)
        || (b + "/").startsWith(a + "/", Qt::CaseInsensitive);
}

// Build the manifest by walking the filesystem. Never use paths read from a
// backup manifest as copy destinations. Include empty folders and hidden files.
QString walk(const QString &root, const QString &copy, QJsonObject &entries, const QString &prefix = {}) {
    QDir dir(root + "/" + prefix);
    if (!dir.exists() || !dir.isReadable())
        return "Pasta inacessível: " + dir.path();
    const auto files = dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo &file : files) {
        const auto key = prefix + file.fileName();
        const auto target = copy + "/" + key;
        if (file.isSymLink() || file.isJunction() || !file.isReadable() || (!file.isDir() && !file.isFile()))
            return "Arquivo inacessível ou link não permitido: " + key;
        if (file.isDir()) {
            if (!copy.isEmpty() && !QDir().mkdir(target))
                return "Não foi possível criar " + target;
            entries.insert(key + "/", "dir");
            auto error = walk(root, copy, entries, key + "/");
            if (!error.isEmpty())
                return error;
        } else {
            QFile source(file.absoluteFilePath());
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!source.open(QIODevice::ReadOnly) || !hash.addData(&source))
                return "Falha de leitura: " + key;
            entries.insert(key, QString::fromLatin1(hash.result().toHex()));
            if (!copy.isEmpty() && !source.copy(target))
                return "Falha ao copiar " + key + ": " + source.errorString();
        }
    }
    return {};
}

QString verifiedCopy(const QString &from, const QString &to, QByteArray &manifest) {
    QJsonObject source, result;
    auto error = walk(from, to, source);
    if (error.isEmpty())
        error = walk(to, {}, result);
    if (!error.isEmpty())
        return error;
    if (source != result || !result.contains("OC/config.plist"))
        return "Falha ao conferir a cópia completa da EFI.";
    manifest = QJsonDocument(result).toJson(QJsonDocument::Compact);
    return {};
}
}

Result save(const QString &efi, const QString &destination) {
    const auto source = QFileInfo(efi).canonicalFilePath();
    const auto parent = QFileInfo(destination).canonicalFilePath();
    if (QFileInfo(efi).isSymLink() || overlaps(source, parent))
        return {{}, "Escolha uma pasta fora da EFI."};
    QTemporaryDir temp(parent + "/.gcp-backup-XXXXXX");
    if (!temp.isValid() || !QDir(temp.path()).mkdir("EFI"))
        return {{}, "Não foi possível criar o backup. Confira a permissão de escrita."};
    QByteArray manifest;
    const auto error = verifiedCopy(source, temp.filePath("EFI"), manifest);
    if (!error.isEmpty())
        return {{}, error};
    QFile hashes(temp.filePath("SHA256.json"));
    if (!hashes.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || hashes.write(manifest) != manifest.size() || !hashes.flush())
        return {{}, "Falha ao salvar a verificação do backup."};
    hashes.close();
    const auto name = parent + "/Backup-EFI-" + suffix();
    if (!QDir().rename(temp.path(), name))
        return {{}, "Não foi possível finalizar o backup."};
    temp.setAutoRemove(false);
    return {name, {}};
}

Result restore(const QString &backup, const QString &efi) {
    const auto source = QFileInfo(backup).canonicalFilePath();
    const auto target = QFileInfo(efi).canonicalFilePath();
    const QFileInfo info(target);
    if (overlaps(source, target) || QFileInfo(efi).isSymLink() || !info.isDir()
        || info.fileName().compare("EFI", Qt::CaseInsensitive) != 0
        || QStorageInfo(target).rootPath() == target || !QFileInfo(target + "/OC/config.plist").isFile())
        return {{}, "Abra a pasta EFI de destino e selecione um backup separado."};
    QFile hashes(source + "/SHA256.json");
    if (QFileInfo(hashes).isSymLink() || !QFileInfo(hashes).isFile() || hashes.size() > 16777216
        || !hashes.open(QIODevice::ReadOnly) || QFileInfo(source + "/EFI").isSymLink())
        return {{}, "Selecione a pasta Backup-EFI com o arquivo SHA256.json."};
    const auto expected = hashes.readAll();
    const auto parent = info.absolutePath();
    QTemporaryDir stage(parent + "/.gcp-restore-XXXXXX");
    if (!stage.isValid())
        return {{}, "Destino sem permissão para restaurar a EFI."};
    QByteArray manifest;
    const auto error = verifiedCopy(source + "/EFI", stage.path(), manifest);
    if (!error.isEmpty())
        return {{}, error};
    QString parseError;
    if (manifest != expected || OpenCore::readConfig(stage.path(), &parseError).isEmpty()
        || QFileInfo(stage.filePath("OC/OpenCore.efi")).size() <= 0)
        return {{}, "Backup alterado ou OpenCore incompleto. A EFI atual foi mantida."};
    const auto previous = parent + "/EFI-anterior-" + suffix();
    QDir dir;
    if (!dir.rename(target, previous))
        return {{}, "Não foi possível preservar a EFI atual. Feche os arquivos abertos."};
    if (!dir.rename(stage.path(), target)) {
        if (!dir.rename(previous, target))
            return {{}, "Não reinicie. Renomeie a pasta " + previous + " para EFI."};
        return {{}, "Restauração interrompida. A EFI anterior foi reposta."};
    }
    stage.setAutoRemove(false);
    return {previous, {}};
}
}
