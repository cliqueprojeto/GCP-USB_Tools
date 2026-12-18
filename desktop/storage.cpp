#include "storage.h"
#include <QCryptographicHash>
#include <QFile>
#include <QProcess>

namespace DesktopStorage {
Result execute(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    if (!process.waitForStarted())
        return {{}, process.errorString()};
    if (!process.waitForFinished(120000)) {
        process.kill();
        process.waitForFinished();
        return {{}, QStringLiteral("A operação excedeu o tempo limite.")};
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
