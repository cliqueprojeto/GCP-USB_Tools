#include "operations.h"

#include <QDir>
#include <QFileInfo>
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
QString nativePath(const Disk &disk) {
    return "\\\\.\\PhysicalDrive" + disk.id;
}

static QString diskCommand(const Disk &disk, const QString &operation) {
    const auto uid = QString::fromLatin1(disk.uniqueId.toUtf8().toBase64());
    return powershell(QString(R"(
        $disk = Get-Disk -Number %1
        $uid = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%2'))
        if ($disk.IsBoot -or $disk.IsSystem -or $disk.BusType -ne 'USB' -or
            $disk.UniqueId -ne $uid -or $disk.Size -ne %3) { throw 'Disco alterado' }
    )").arg(disk.id, uid, QString::number(disk.size)) + operation, runLong).error;
}

QString formatExternal(const Disk &disk, const QString &format) {
    if (format == "FAT32" && disk.size > 32LL * 1024 * 1024 * 1024)
        return "Use exFAT para discos maiores que 32 GiB.";
    return diskCommand(disk, QString(R"(
        if ($disk.IsReadOnly) { throw 'Disco protegido contra escrita' }
        if ($disk.PartitionStyle -ne 'RAW') {
            $disk | Clear-Disk -RemoveData -RemoveOEM -Confirm:$false
        }
        Initialize-Disk -Number $disk.Number -PartitionStyle GPT
        New-Partition -DiskNumber $disk.Number -UseMaximumSize -AssignDriveLetter |
            Format-Volume -FileSystem %1 -NewFileSystemLabel GCPUSB -Confirm:$false
    )").arg(format == "FAT32" ? "FAT32" : "exFAT"));
}

QString mountEfi(const Disk &disk) {
    return diskCommand(disk, R"(
        $efi = Get-Partition -DiskNumber $disk.Number | Where-Object {
            $_.GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
        } | Select-Object -First 1
        if (!$efi) { throw 'Partição EFI não encontrada' }
        if (!$efi.DriveLetter) { $efi | Add-PartitionAccessPath -AssignDriveLetter }
    )");
}

QString mountSystemEfi() {
    return powershell(R"(
        $disk = @(Get-Disk | Where-Object { $_.IsBoot -or $_.IsSystem })[0]
        if (!$disk) { throw 'Disco do sistema não encontrado' }
        $efi = Get-Partition -DiskNumber $disk.Number | Where-Object {
            $_.GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
        } | Select-Object -First 1
        if (!$efi) { throw 'Partição EFI não encontrada' }
        if (!$efi.DriveLetter) { $efi | Add-PartitionAccessPath -AssignDriveLetter }
    )", runLong).error;
}

// Reads a ConvertTo-Json result that may be a single object or an array.
static QJsonArray jsonRows(const QByteArray &out) {
    const auto doc = QJsonDocument::fromJson(out);
    if (doc.isArray())
        return doc.array();
    if (doc.isObject())
        return QJsonArray{doc.object()};
    return {};
}

// The EFI system partitions on one external disk, for the EFI & Kexts page.
QVariantList efiPartitionsOf(const Disk &disk) {
    QVariantList found;
    const auto uid = QString::fromLatin1(disk.uniqueId.toUtf8().toBase64());
    const auto result = powershell(QString(R"(
        $disk = Get-Disk -Number %1
        $uid = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%2'))
        if ($disk.UniqueId -ne $uid) { exit 0 }
        $rows = @(Get-Partition -DiskNumber %1 | Where-Object {
            $_.GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
        } | ForEach-Object {
            [pscustomobject]@{num=$_.PartitionNumber; size=$_.Size; letter=([string]$_.DriveLetter)}
        })
        ConvertTo-Json -InputObject $rows -Compress
    )").arg(disk.id, uid), execute);
    if (!result.error.isEmpty())
        return found;
    for (const auto &value : jsonRows(result.output)) {
        const auto row = value.toObject();
        const QString letter = row.value("letter").toString().trimmed();
        const QString mount = QRegularExpression("^[A-Z]$").match(letter).hasMatch()
                                  ? letter + ":/" : QString();
        found << QVariantMap{
            {"path", "Disco " + disk.id + " partição " + QString::number(row.value("num").toInt())},
            {"name", "EFI"}, {"label", "EFI"}, {"fstype", "EFI"}, {"efi", true},
            {"size", row.value("size").toInteger()}, {"mountpoint", mount}};
    }
    return found;
}

QVariantList systemEfiPartitions() {
    QVariantList found;
    const auto result = powershell(R"(
        $disk = @(Get-Disk | Where-Object { $_.IsBoot -or $_.IsSystem })[0]
        if (!$disk) { exit 0 }
        $rows = @(Get-Partition -DiskNumber $disk.Number | Where-Object {
            $_.GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
        } | ForEach-Object {
            [pscustomobject]@{num=$_.PartitionNumber; size=$_.Size;
                              letter=([string]$_.DriveLetter); number=$disk.Number;
                              model=([string]$disk.FriendlyName)}
        })
        ConvertTo-Json -InputObject $rows -Compress
    )", execute);
    if (!result.error.isEmpty())
        return found;
    for (const auto &value : jsonRows(result.output)) {
        const auto row = value.toObject();
        const QString letter = row.value("letter").toString().trimmed();
        const QString mount = QRegularExpression("^[A-Z]$").match(letter).hasMatch()
                                  ? letter + ":/" : QString();
        const QString model = row.value("model").toString().isEmpty()
                                  ? QStringLiteral("Disco do sistema") : row.value("model").toString();
        found << QVariantMap{
            {"path", "Disco " + QString::number(row.value("number").toInt()) + " partição "
                         + QString::number(row.value("num").toInt())},
            {"name", "EFI"}, {"label", "EFI"}, {"fstype", "EFI"}, {"efi", true},
            {"size", row.value("size").toInteger()}, {"mountpoint", mount},
            {"system", true}, {"model", model},
            {"drive", "Disco " + QString::number(row.value("number").toInt())}};
    }
    return found;
}

// Disk images attached now (Mount-DiskImage), shaped for the Images page.
QVariantList attachedImages() {
    QVariantList images;
    const auto result = powershell(R"(
        $rows = @(Get-CimInstance -Namespace root\Microsoft\Windows\Storage -ClassName MSFT_DiskImage |
            Where-Object { $_.Attached -and $_.ImagePath } | ForEach-Object {
            $img = $_
            $letters = @()
            try {
                $num = ($img | Get-DiskImage | Get-Disk -ErrorAction SilentlyContinue).Number
                if ($num -ne $null) {
                    $letters = @(Get-Partition -DiskNumber $num -ErrorAction SilentlyContinue |
                        Where-Object { $_.DriveLetter } | ForEach-Object { [string]$_.DriveLetter + ':\' })
                }
            } catch {}
            [pscustomobject]@{image=$img.ImagePath; mounts=$letters}
        })
        ConvertTo-Json -InputObject $rows -Compress -Depth 4
    )", execute);
    if (!result.error.isEmpty())
        return images;
    for (const auto &value : jsonRows(result.output)) {
        const auto row = value.toObject();
        const QString path = row.value("image").toString();
        if (path.isEmpty())
            continue;
        QStringList mounts;
        for (const auto &letter : row.value("mounts").toArray())
            mounts << letter.toString();
        images << QVariantMap{{"loop", path}, {"image", path},
                              {"name", QFileInfo(path).fileName()}, {"mountpoints", mounts}};
    }
    return images;
}

// Checks and repairs every file system on the external disk.
QString repairDisk(const Disk &disk) {
    return diskCommand(disk, R"(
        $letters = @(Get-Partition -DiskNumber $disk.Number |
            Where-Object { $_.DriveLetter } | ForEach-Object { $_.DriveLetter })
        if ($letters.Count -eq 0) { throw 'A unidade não tem volumes com letra para reparar.' }
        foreach ($l in $letters) { Repair-Volume -DriveLetter $l -OfflineScanAndFix }
    )");
}

// Erases the disk (FAT32/GPT) and copies an OpenCore EFI folder onto it so the
// stick boots macOS. The whole disk is wiped first.
QString createOpenCoreUsb(const Disk &disk, const QString &efiFolder) {
    const QString encoded = QString::fromLatin1(QDir::toNativeSeparators(efiFolder).toUtf8().toBase64());
    return diskCommand(disk, QString(R"(
        $src = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%1'))
        if (Test-Path (Join-Path $src 'EFI')) { $src = Join-Path $src 'EFI' }
        if (!(Test-Path $src)) { throw 'A pasta EFI do OpenCore não foi encontrada.' }
        if ($disk.IsReadOnly) { throw 'Disco protegido contra escrita' }
        if ($disk.PartitionStyle -ne 'RAW') { $disk | Clear-Disk -RemoveData -RemoveOEM -Confirm:$false }
        Initialize-Disk -Number $disk.Number -PartitionStyle GPT
        # A 2 GB FAT32 boot partition keeps Format-Volume within its FAT32 limit.
        $part = New-Partition -DiskNumber $disk.Number -Size 2GB -AssignDriveLetter
        $part | Format-Volume -FileSystem FAT32 -NewFileSystemLabel OPENCORE -Confirm:$false | Out-Null
        $root = [string]$part.DriveLetter + ':\'
        Copy-Item -Path $src -Destination (Join-Path $root 'EFI') -Recurse -Force
        if (!(Test-Path (Join-Path $root 'EFI\BOOT\BOOTx64.efi'))) {
            throw 'O EFI copiado não contém EFI\BOOT\BOOTx64.efi.'
        }
    )").arg(encoded));
}

QString hardwareReport() {
    const auto result = powershell(R"(
        Get-CimInstance Win32_ComputerSystem | Format-List Manufacturer,Model,TotalPhysicalMemory
        Get-CimInstance Win32_Processor | Format-List Name,NumberOfCores,NumberOfLogicalProcessors
        Get-CimInstance Win32_VideoController | Format-List Name,DriverVersion,PNPDeviceID
        Get-CimInstance Win32_NetworkAdapter -Filter 'PhysicalAdapter=True' | Format-List Name,PNPDeviceID
        Get-Disk | Format-Table Number,FriendlyName,HealthStatus,BusType,Size
        Get-PnpDevice -PresentOnly | Where-Object Status -ne OK | Format-Table Class,FriendlyName,Status
    )", execute);
    return result.error.isEmpty() ? QString::fromUtf8(result.output) : result.error;
}
}
