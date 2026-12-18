#include "storage.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace DesktopStorage {
static Result powershell(const QString &script, const Command &run) {
    const QString program = qEnvironmentVariable("SystemRoot", "C:\\Windows")
        + "/System32/WindowsPowerShell/v1.0/powershell.exe";
    const QString preamble = "$ErrorActionPreference='Stop'; [Console]::OutputEncoding="
                             "[System.Text.UTF8Encoding]::new($false); ";
    return run(program, {"-NoLogo", "-NoProfile", "-NonInteractive", "-Command", preamble + script});
}

QList<Disk> externalDisks(QString &error, const Command &run) {
    const auto result = powershell(R"(
        $rows = @(Get-Disk | Where-Object {
            $_.BusType -eq 'USB' -and !$_.IsBoot -and !$_.IsSystem -and !$_.IsOffline
        } | ForEach-Object {
            $disk = $_
            $letters = @(Get-Partition -DiskNumber $disk.Number | Where-Object {
                $_.DriveLetter -match '^[A-Z]$'
            } | ForEach-Object { [string]$_.DriveLetter })
            [pscustomobject]@{number=$disk.Number; name=$disk.FriendlyName; size=$disk.Size;
                              volumes=$letters; uid=$disk.UniqueId}
        })
        ConvertTo-Json -InputObject $rows -Compress
    )", run);
    error = result.error;
    if (!error.isEmpty())
        return {};
    const auto data = QJsonDocument::fromJson(result.output);
    if (!data.isArray()) {
        error = "Resposta inválida do serviço de discos do Windows.";
        return {};
    }
    QList<Disk> disks;
    for (const auto &item : data.array()) {
        const auto row = item.toObject();
        const int number = row.value("number").toInt(-1);
        const auto uid = row.value("uid").toString();
        if (number < 0 || uid.isEmpty())
            continue;
        Disk disk{QString::number(number), row.value("name").toString(), row.value("size").toInteger(), {}, uid};
        for (const auto &letter : row.value("volumes").toArray()) {
            if (QRegularExpression("^[A-Z]$").match(letter.toString()).hasMatch())
                disk.volumes << letter.toString() + ":/";
        }
        disks << disk;
    }
    return disks;
}

QString eject(const Disk &disk, const Command &run) {
    QString error;
    const auto disks = externalDisks(error, run);
    for (const auto &current : disks) {
        if (disk.id != current.id || disk.uniqueId != current.uniqueId || current.volumes.isEmpty())
            continue;
        // Only a validated drive letter is inserted into the Shell command.
        return powershell(QString(R"(
            $shell = New-Object -ComObject Shell.Application
            $drive = $shell.Namespace(17).ParseName('%1:')
            $drive.InvokeVerb('Eject')
            for ($i=0; $i -lt 20; $i++) {
                Start-Sleep -Milliseconds 500
                if (!(Test-Path '%1:\')) { exit 0 }
            }
            throw 'Windows could not eject the volume.'
        )").arg(current.volumes.first().left(1)), run).error;
    }
    return error.isEmpty() ? QStringLiteral("Verifique a unidade e a letra do volume.") : error;
}

QString mountImage(const QString &path, QStringList &folders, const Command &run) {
    folders.clear();
    if (!QRegularExpression(R"(\.(iso|vhdx?)$)", QRegularExpression::CaseInsensitiveOption).match(path).hasMatch())
        return "O Windows monta imagens ISO, VHD e VHDX.";
    // Pass the path as data, including any PowerShell metacharacters.
    const QString encoded = QString::fromLatin1(QDir::toNativeSeparators(path).toUtf8().toBase64());
    const auto result = powershell(QString(R"(
        $path = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%1'))
        $image = Mount-DiskImage -ImagePath $path -Access ReadOnly -PassThru
        $image | Get-Volume | ForEach-Object { [string]$_.DriveLetter }
    )").arg(encoded), run);
    if (!result.error.isEmpty())
        return result.error;
    for (const auto &line : QString::fromUtf8(result.output).split('\n')) {
        if (QRegularExpression("^[A-Z]$").match(line.trimmed()).hasMatch())
            folders << line.trimmed() + ":/";
    }
    return folders.isEmpty() ? QStringLiteral("A imagem não recebeu uma letra de unidade.") : QString();
}

QString unmountImage(const QString &path, const Command &run) {
    const QString encoded = QString::fromLatin1(QDir::toNativeSeparators(path).toUtf8().toBase64());
    return powershell(QString(R"(
        $path = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%1'))
        Dismount-DiskImage -ImagePath $path
    )").arg(encoded), run).error;
}
}
