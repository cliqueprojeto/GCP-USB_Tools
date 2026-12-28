// Native hardware scan on Windows (compiled only on Windows; see windows/CMakeLists.txt).
//
// Reads the processor, graphics, Wi-Fi/Ethernet and machine identity through
// CIM (the modern WMI), exactly the fields a Hackintosh guide asks for, in the
// same shape HwScan::scan() returns on macOS and Linux. Nothing is changed and
// no administrator rights are needed.
#include "hwscan.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QVariantList>
#include <QVariantMap>

namespace {

// PCI\VEN_10DE&DEV_1C8C&... -> {"10de", "1c8c"}
QPair<QString, QString> pciIds(const QString &pnp) {
    static const QRegularExpression re(QStringLiteral("VEN_([0-9A-Fa-f]{4})&DEV_([0-9A-Fa-f]{4})"));
    const auto m = re.match(pnp);
    if (!m.hasMatch())
        return {};
    return {m.captured(1).toLower(), m.captured(2).toLower()};
}

QVariantMap device(const QString &pnp, const QString &name) {
    const auto ids = pciIds(pnp);
    if (ids.first.isEmpty())
        return {};
    return {{"vendor", ids.first}, {"device", ids.second},
            {"id", ids.first + ":" + ids.second},
            {"name", name.isEmpty() ? ids.first + ":" + ids.second : name}};
}

QString runPowerShell(const QString &script) {
    QProcess ps;
    ps.start("powershell", {"-NoProfile", "-NonInteractive", "-Command", script});
    if (!ps.waitForStarted(10000) || !ps.waitForFinished(30000))
        return {};
    return QString::fromUtf8(ps.readAllStandardOutput());
}

} // namespace

QVariantMap HwScan::scan() {
    // One CIM round-trip, returned as JSON so parsing stays robust.
    static const QString script = QStringLiteral(
        "$ErrorActionPreference='SilentlyContinue';"
        "$cpu=Get-CimInstance Win32_Processor|Select-Object -First 1;"
        "$gpu=Get-CimInstance Win32_VideoController;"
        "$net=Get-CimInstance Win32_NetworkAdapter|Where-Object{$_.PNPDeviceID -like 'PCI*'};"
        "$cs=Get-CimInstance Win32_ComputerSystem;"
        "$bb=Get-CimInstance Win32_BaseBoard;"
        "$bios=Get-CimInstance Win32_BIOS;"
        "$o=[ordered]@{cpuName=$cpu.Name;cpuMaker=$cpu.Manufacturer;cpuDesc=$cpu.Description;"
        "cores=$cpu.NumberOfCores;threads=$cpu.NumberOfLogicalProcessors;"
        "gpus=@($gpu|ForEach-Object{@{name=$_.Name;pnp=$_.PNPDeviceID}});"
        "nets=@($net|ForEach-Object{@{name=$_.Name;conn=$_.NetConnectionID;pnp=$_.PNPDeviceID}});"
        "maker=$cs.Manufacturer;model=$cs.Model;ptype=$cs.PCSystemType;"
        "board=$bb.Product;bios=$bios.SMBIOSBIOSVersion};"
        "$o|ConvertTo-Json -Depth 5 -Compress");

    const QJsonObject root = QJsonDocument::fromJson(runPowerShell(script).toUtf8()).object();

    // CPU: pull Family/Model out of the description string.
    const QString desc = root.value("cpuDesc").toString();
    int family = 0, model = 0;
    const auto famM = QRegularExpression(QStringLiteral("Family (\\d+)")).match(desc);
    const auto modM = QRegularExpression(QStringLiteral("Model (\\d+)")).match(desc);
    if (famM.hasMatch()) family = famM.captured(1).toInt();
    if (modM.hasMatch()) model = modM.captured(1).toInt();

    const QString maker = root.value("cpuMaker").toString();
    QVariantMap cpu{
        {"vendor", maker.contains("AMD", Qt::CaseInsensitive) ? "amd"
                   : maker.contains("Intel", Qt::CaseInsensitive) ? "intel" : "other"},
        {"family", family}, {"model", model},
        {"modelHex", QStringLiteral("0x%1").arg(model, 0, 16)},
        {"name", root.value("cpuName").toString().trimmed()},
        {"cores", root.value("cores").toInt()},
        {"threads", root.value("threads").toInt()}};

    QVariantList gpus;
    for (const QJsonValue &v : root.value("gpus").toArray()) {
        const QVariantMap d = device(v.toObject().value("pnp").toString(),
                                     v.toObject().value("name").toString());
        if (!d.isEmpty())
            gpus << d;
    }

    QVariantList wifi, ethernet;
    static const QRegularExpression wireless(
        QStringLiteral("wi-?fi|wireless|wlan|802\\.11"), QRegularExpression::CaseInsensitiveOption);
    for (const QJsonValue &v : root.value("nets").toArray()) {
        const QJsonObject n = v.toObject();
        const QVariantMap d = device(n.value("pnp").toString(), n.value("name").toString());
        if (d.isEmpty())
            continue;
        const QString label = n.value("name").toString() + " " + n.value("conn").toString();
        (wireless.match(label).hasMatch() ? wifi : ethernet) << d;
    }

    const int ptype = root.value("ptype").toInt();   // 2 = mobile (laptop)
    QVariantMap machine{
        {"type", ptype == 2 ? "laptop" : "desktop"},
        {"product", root.value("model").toString().trimmed()},
        {"board", root.value("board").toString().trimmed()},
        {"vendor", root.value("maker").toString().trimmed()},
        {"bios", root.value("bios").toString().trimmed()}};

    return {{"cpu", cpu}, {"gpus", gpus}, {"wifi", wifi}, {"ethernet", ethernet},
            {"bluetooth", QVariantList{}}, {"audio", QVariantList{}}, {"machine", machine}};
}

QVariantMap HwScan::parseLspciLine(const QString &) { return {}; }
