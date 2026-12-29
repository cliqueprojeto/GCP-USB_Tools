#include "storage.h"
#include <QCryptographicHash>
#include <QFile>
#include <QProcess>

namespace DesktopStorage {
Result execute(const QString &program, const QStringList &arguments) {
    return executeTimed(program, arguments, 30000);
}

Result executeTimed(const QString &program, const QStringList &arguments, int timeoutMs) {
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    if (!process.waitForStarted())
        return {{}, process.errorString()};
    // execute() runs only quick, read-only queries (diskutil/hdiutil, Get-Disk).
    // The startup disk scan runs through here on a worker that keeps the app
    // alive until it returns, so this bound must stay well under the time a user
    // (or the CI smoke test) waits for the window to close: a cold PowerShell
    // that stalls must never freeze the quit. The refresh button retries.
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(3000);
        const auto operation = program == "/usr/sbin/diskutil"
            ? "diskutil " + arguments.join(' ') : program;
        return {{}, QStringLiteral("Tempo esgotado em %1 (%2 s).").arg(operation).arg(timeoutMs / 1000)};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString message = QString::fromUtf8(process.readAllStandardError()).trimmed();
        return {{}, message.isEmpty() ? QStringLiteral("Falha ao executar %1").arg(program) : message};
    }
    return {process.readAllStandardOutput(), {}};
}

QString sha256(const QString &path, QString &error) {
    error.clear();
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        error = file.errorString();
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}
}
