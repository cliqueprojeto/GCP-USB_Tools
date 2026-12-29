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

static QString diskCommand(const Disk &disk, const QString &operation, const Command &run = runLong) {
    if (!QRegularExpression("^[0-9]+$").match(disk.id).hasMatch() || disk.uniqueId.isEmpty() || disk.size <= 0)
        return "Identidade do disco indisponível.";
    const auto uid = QString::fromLatin1(disk.uniqueId.toUtf8().toBase64());
    return powershell(QString(R"(
        $disk = Get-Disk -Number %1
        $uid = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%2'))
        if ($disk.IsBoot -or $disk.IsSystem -or $disk.BusType -ne 'USB' -or
            $disk.UniqueId -ne $uid -or $disk.Size -ne %3) { throw 'Disco alterado' }
    )").arg(disk.id, uid, QString::number(disk.size)) + operation, run).error;
}

QString formatWindows(const Job &job, const Command &run) {
    const auto &disk = job.disk;
    const QString scheme = job.options.isEmpty() ? "GPT" : job.options;
    const QString label = job.file.isEmpty() ? "GCPUSB" : job.file;
    if (!QStringList{"GPT", "MBR"}.contains(scheme)
        || !QStringList{"exFAT", "FAT32", "NTFS"}.contains(job.format)
        || !QRegularExpression("^[A-Za-z0-9][A-Za-z0-9 _-]{0,10}$").match(label).hasMatch())
        return "Use GPT ou MBR e um nome de até 11 letras sem acentos ou números.";
    if (scheme == "MBR" && disk.size > 2LL * 1024 * 1024 * 1024 * 1024)
        return "Use GPT para discos maiores que 2 TiB.";
    if (job.format == "FAT32" && disk.size > 32LL * 1024 * 1024 * 1024)
        return "Use exFAT para discos maiores que 32 GiB.";
    return diskCommand(disk, QString(R"(
        if ($disk.IsReadOnly -or $disk.IsOffline) { throw 'Disco protegido ou indisponível' }
        if ($disk.PartitionStyle -ne 'RAW') {
            $disk | Clear-Disk -RemoveData -RemoveOEM -Confirm:$false
        }
        Initialize-Disk -Number $disk.Number -PartitionStyle %1
        $volume = New-Partition -DiskNumber $disk.Number -UseMaximumSize -AssignDriveLetter |
            Format-Volume -FileSystem %2 -NewFileSystemLabel '%3' -Confirm:$false
        if (!$volume -or $volume.FileSystem -ne '%2' -or $volume.FileSystemLabel -ne '%3') {
            throw 'Confira o volume criado no Gerenciamento de Disco.'
        }
    )").arg(scheme, job.format, label), run);
}

QString formatExternal(const Disk &disk, const QString &format) {
    return formatWindows(Job{"format", disk, {}, {}, format});
}

QString changeWindowsEfi(const Job &job, const Command &run) {
    const auto match = QRegularExpression("^Disco ([0-9]+) partição ([1-9][0-9]*)$").match(job.file);
    const bool system = job.action == "efi-system";
    if (!match.hasMatch() || (!system && job.disk.id != match.captured(1))
        || (!system && job.action != "efi" && job.action != "efi-unmount"))
        return "Partição EFI inválida.";
    const auto operation = QString(R"(
        $efi = Get-Partition -DiskNumber $disk.Number -PartitionNumber %1
        if (!$efi -or $efi.GptType -ne '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}') {
            throw 'A partição selecionada não é uma EFI.'
        }
        $letter = [string]$efi.DriveLetter
    )").arg(match.captured(2)) + (job.action == "efi-unmount" ? QString(R"(
        if ($letter -match '^[A-Z]$') {
            $efi | Remove-PartitionAccessPath -AccessPath ($letter + ':\') -Confirm:$false
        }
    )") : QString(R"(
        if ($letter -notmatch '^[A-Z]$') {
            $efi | Add-PartitionAccessPath -AssignDriveLetter
        }
    )"));
    if (system)
        return powershell(QString(R"(
            $disk = Get-Disk -Number %1
            if (!$disk.IsBoot -and !$disk.IsSystem) { throw 'Disco do sistema alterado.' }
        )").arg(match.captured(1)) + operation, run).error;
    return diskCommand(job.disk, operation, run);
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
        $disk = @(Get-Disk | Where-Object { $_.IsBoot -or $_.IsSystem } | Sort-Object IsSystem -Descending)[0]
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
        $disk = @(Get-Disk | Where-Object { $_.IsBoot -or $_.IsSystem } | Sort-Object IsSystem -Descending)[0]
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

// Builds a bootable Windows Setup stick: formats the disk FAT32/GPT, copies the
// ISO's files, splits an install.wim over 4 GB so it fits FAT32 (via DISM's
// Split-WindowsImage), and writes the chosen autounattend.xml and app script.
QString createWindowsUsb(const Disk &disk, const QString &iso, const QString &optionsJson) {
    const Unattend::Options answers = windowsAnswers(optionsJson);
    const QString isoB64 = QString::fromLatin1(QDir::toNativeSeparators(iso).toUtf8().toBase64());
    const QString xmlB64 = answers.any()
        ? QString::fromLatin1(Unattend::build(answers).toBase64()) : QString();
    const QString appsB64 = answers.wingetApps.isEmpty()
        ? QString() : QString::fromLatin1(Unattend::appsScript(answers.wingetApps).toBase64());
    return diskCommand(disk, QString(R"(
        $isoPath = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('%1'))
        $xmlB64 = '%2'
        $appsB64 = '%3'
        if (!(Test-Path $isoPath)) { throw 'ISO não encontrada.' }
        if ($disk.IsReadOnly) { throw 'Disco protegido contra escrita' }
        $mount = Mount-DiskImage -ImagePath $isoPath -StorageType ISO -PassThru
        try {
            $isoLetter = ($mount | Get-Volume).DriveLetter
            if (!$isoLetter) { Start-Sleep -Seconds 2; $isoLetter = ($mount | Get-Volume).DriveLetter }
            if (!$isoLetter) { throw 'A ISO não montou.' }
            $isoRoot = [string]$isoLetter + ':\'
            $sources = Join-Path $isoRoot 'sources'
            if (!(Test-Path $sources)) { throw 'Esta ISO não tem a pasta sources: não é o Windows Setup.' }
            $wim = Get-ChildItem (Join-Path $sources '*') -Include install.wim,install.esd -File | Select-Object -First 1
            $big = $wim -and ($wim.Length -ge 4GB)
            if ($big -and $wim.Extension -eq '.esd') {
                throw 'A install.esd acima de 4 GB não pode ser dividida; use uma ISO com install.wim.'
            }
            if ($disk.PartitionStyle -ne 'RAW') { $disk | Clear-Disk -RemoveData -RemoveOEM -Confirm:$false }
            Initialize-Disk -Number $disk.Number -PartitionStyle GPT
            $part = New-Partition -DiskNumber $disk.Number -UseMaximumSize -AssignDriveLetter
            $part | Format-Volume -FileSystem FAT32 -NewFileSystemLabel WINDOWS -Confirm:$false | Out-Null
            $usb = [string]$part.DriveLetter + ':\'
            robocopy $isoRoot $usb /E /NFL /NDL /NJH /NJS /NP /R:1 /W:1 /XF install.wim install.esd | Out-Null
            if ($LASTEXITCODE -ge 8) { throw 'A cópia dos arquivos do Windows falhou.' }
            if ($wim) {
                if ($big) {
                    Split-WindowsImage -ImagePath $wim.FullName -SplitImagePath (Join-Path $usb 'sources\install.swm') -FileSize 3800 | Out-Null
                } else {
                    Copy-Item $wim.FullName (Join-Path $usb ('sources\' + $wim.Name)) -Force
                }
            }
            if ($xmlB64 -ne '') {
                [IO.File]::WriteAllBytes((Join-Path $usb 'autounattend.xml'), [Convert]::FromBase64String($xmlB64))
            }
            if ($appsB64 -ne '') {
                $dst = Join-Path $usb 'sources\$OEM$\$$\Setup\Scripts\gcp-apps.ps1'
                New-Item -ItemType Directory -Force -Path (Split-Path $dst) | Out-Null
                [IO.File]::WriteAllBytes($dst, [Convert]::FromBase64String($appsB64))
            }
        } finally {
            Dismount-DiskImage -ImagePath $isoPath | Out-Null
        }
    )").arg(isoB64, xmlB64, appsB64));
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
