#include "hackmatch.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace {

// The macOS entry whose major version is the highest at or below the cap.
QVariantMap macosForCap(const QVariantList &releases, int cap) {
    QVariantMap best;
    int bestMajor = -1;
    for (const QVariant &value : releases) {
        const QVariantMap release = value.toMap();
        const int major = release.value("major").toInt();
        if (major <= cap && major > bestMajor && release.value("intelSupported").toBool() != false) {
            best = release;
            bestMajor = major;
        }
    }
    return best;
}

bool listHasInt(const QVariantList &list, int value) {
    for (const QVariant &item : list)
        if (item.toInt() == value)
            return true;
    return false;
}

bool devicesContain(const QVariant &devices, const QString &device) {
    for (const QVariant &value : devices.toList())
        if (value.toString().compare(device, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

// The database stores maxMacos as a number (26, 15, 12); -1 means "no cap".
int maxCapOf(const QVariantMap &entry, const QString &key = "maxMacos") {
    const QVariant value = entry.value(key);
    return value.isValid() ? value.toInt() : 1000;
}

QVariantMap matchCpu(const QVariantMap &cpu, const QVariantMap &db) {
    const QString vendor = cpu.value("vendor").toString();
    const int model = cpu.value("model").toInt();
    const QVariantList table = db.value(vendor == "amd" ? "amdCpu" : "intelCpu").toList();
    for (const QVariant &value : table) {
        const QVariantMap entry = value.toMap();
        if (listHasInt(entry.value("cpuModelHex").toList(), model) || listHasInt(entry.value("models").toList(), model)) {
            const bool laptop = true;  // chosen by the caller's machine type
            Q_UNUSED(laptop)
            return entry;
        }
    }
    return {};
}

QVariantMap matchById(const QString &table, const QVariantMap &device, const QVariantMap &db, const QString &devicesKey = "devices") {
    for (const QVariant &value : db.value(table).toList()) {
        const QVariantMap entry = value.toMap();
        if (entry.value("vendor").toString().compare(device.value("vendor").toString(), Qt::CaseInsensitive) == 0
            && devicesContain(entry.value(devicesKey), device.value("device").toString()))
            return entry;
    }
    return {};
}

// A component line for the report, with the status the UI colours by.
QVariantMap component(const QString &part, const QString &name, const QString &id, const QString &status,
                      const QVariantMap &entry) {
    QVariantMap line{{"part", part}, {"name", name}, {"id", id}, {"status", status}};
    if (!entry.isEmpty()) {
        line.insert("support", entry.value("support"));
        line.insert("note", entry.value("notes").isValid() ? entry.value("notes") : entry.value("note"));
        line.insert("confidence", entry.value("confidence"));
        if (entry.contains("maxMacos"))
            line.insert("maxMacos", entry.value("maxMacos"));
        QStringList kexts;
        for (const QVariant &k : entry.value("kexts").toList())
            kexts << k.toString();
        if (entry.contains("kext"))
            kexts << entry.value("kext").toString();
        line.insert("kexts", kexts);
    }
    return line;
}

void addKext(QVariantList *list, QStringList *seen, const QVariantMap &kexts, const QString &name,
             const QString &reason, bool manual = false) {
    if (seen->contains(name) || !kexts.contains(name))
        return;
    *seen << name;
    const QVariantMap entry = kexts.value(name).toMap();
    *list << QVariantMap{{"name", name}, {"repo", entry.value("repo")}, {"bundles", entry.value("bundles")},
                         {"reason", reason}, {"manual", manual}};
}

} // namespace

QVariantMap HackMatch::database() {
    QFile file(":/data/hackdb.json");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
}

QVariantMap HackMatch::evaluate(const QVariantMap &scan, const QVariantMap &db) {
    if (db.isEmpty())
        return {};
    const QVariantMap machine = scan.value("machine").toMap();
    const bool laptop = machine.value("type").toString() == "laptop";
    const QVariantMap cpu = scan.value("cpu").toMap();
    const QVariantMap kextDb = db.value("kexts").toMap();

    QVariantList components, blockers, kexts;
    QStringList seenKexts;
    int cap = 1000;
    auto limit = [&](int value) { cap = std::min(cap, value); };

    // Always-present kexts, in load order.
    addKext(&kexts, &seenKexts, kextDb, "Lilu", "base");
    addKext(&kexts, &seenKexts, kextDb, "VirtualSMC", "base");
    addKext(&kexts, &seenKexts, kextDb, "WhateverGreen", "graphics");
    addKext(&kexts, &seenKexts, kextDb, "USBToolBox", "USB ports");

    // CPU.
    const QVariantMap cpuEntry = matchCpu(cpu, db);
    const QString cpuName = cpu.value("name").toString();
    QVariantMap cpuLine{{"part", "cpu"}, {"name", cpuName}, {"vendor", cpu.value("vendor")}};
    QString smbios;
    QString config;
    if (cpuEntry.isEmpty()) {
        cpuLine.insert("status", "unsupported");
        cpuLine.insert("codename", QString());
        blockers << QVariantMap{{"severity", "warning"}, {"both", QObject::tr("This processor isn't in the database; it may still work, but the macOS ceiling and SMBIOS below are a guess.")}};
    } else {
        cpuLine.insert("codename", cpuEntry.value("codename").isValid() ? cpuEntry.value("codename") : cpuEntry.value("name"));
        cpuLine.insert("status", "native");
        limit(maxCapOf(cpuEntry));
        smbios = laptop ? cpuEntry.value("laptopSmbios").toString() : cpuEntry.value("desktopSmbios").toString();
        if (smbios.isEmpty())
            smbios = cpuEntry.value(laptop ? "desktopSmbios" : "laptopSmbios").toString();
        config = (laptop && cpuEntry.contains("laptopDortaniaConfig")) ? cpuEntry.value("laptopDortaniaConfig").toString()
                                                                       : cpuEntry.value("dortaniaConfig").toString();
        cpuLine.insert("maxMacos", cpuEntry.value("maxMacos"));
        cpuLine.insert("note", cpuEntry.value("notes"));
    }
    const bool amd = cpu.value("vendor").toString() == "amd";
    if (amd) {
        addKext(&kexts, &seenKexts, kextDb, "AppleMCEReporterDisabler", "AMD");
        addKext(&kexts, &seenKexts, kextDb, "AmdTscSync", "AMD");
        addKext(&kexts, &seenKexts, kextDb, "CpuTopologyRebuild", "AMD");
        addKext(&kexts, &seenKexts, kextDb, "RestrictEvents", "AMD");
        // AMD CPUs don't have a Dortania Intel platform; they use their own
        // quirk/ACPI/patch set, named amd-zen or amd-zen-laptop in the base.
        if (config.isEmpty() && !cpuEntry.isEmpty())
            config = laptop ? "amd-zen-laptop" : "amd-zen";
    }
    components << cpuLine;

    // Graphics. A laptop's unsupported discrete GPU is just disabled; a
    // desktop whose only GPU is unsupported can't display the installer.
    bool anyGpuWorks = false;
    const QVariantList gpus = scan.value("gpus").toList();
    for (const QVariant &value : gpus) {
        const QVariantMap gpu = value.toMap();
        const QVariantMap entry = matchById("gpu", gpu, db);
        const QString support = entry.value("support").toString();
        QString status = "unsupported";
        if (support == "native" || support == "whatevergreen")
            status = "native", anyGpuWorks = true;
        else if (support == "nootedred" || support == "oclp")
            status = "manual", anyGpuWorks = true;
        // A GPU that drives the display sets the macOS ceiling too, NootedRed
        // included: its driver stops at whatever macOS the database records.
        if (status != "unsupported")
            limit(maxCapOf(entry));
        components << component("gpu", entry.value("name").toString().isEmpty() ? gpu.value("name").toString() : entry.value("name").toString(),
                               gpu.value("id").toString(), status, entry);
        if (support == "nootedred") {
            // The database's blocker carries the license wording; never fetch it.
            for (const QVariant &b : db.value("blockers").toList())
                if (b.toMap().value("match") == "amd-laptop-igpu-nootedred")
                    blockers << QVariantMap{{"severity", "warning"}, {"pt", b.toMap().value("message_pt")}, {"en", b.toMap().value("message_en")}};
            addKext(&kexts, &seenKexts, kextDb, "NootedRed", "AMD iGPU — add it yourself (license)", true);
        }
    }

    // CPU-model blockers (precise: Intel 11th-gen+ laptops, and the like).
    for (const QVariant &value : db.value("blockers").toList()) {
        const QVariantMap blocker = value.toMap();
        if (blocker.contains("cpuModels") && cpu.value("vendor") == "intel"
            && listHasInt(blocker.value("cpuModels").toList(), cpu.value("model").toInt())) {
            blockers << QVariantMap{{"severity", blocker.value("severity") == "fatal" ? "fatal" : "warning"},
                                    {"pt", blocker.value("message_pt")}, {"en", blocker.value("message_en")}};
            if (blocker.value("severity") == "fatal")
                anyGpuWorks = false;
        }
    }

    // Network and audio.
    auto network = [&](const QString &table, const QString &part) {
        for (const QVariant &value : scan.value(part).toList()) {
            const QVariantMap device = value.toMap();
            const QVariantMap entry = matchById(table, device, db);
            const QString support = entry.value("support").toString();
            QString status = entry.isEmpty() ? "unsupported" : "kext";
            if (entry.value("partial").toBool())
                status = "partial";
            if (support == "unsupported" || (entry.isEmpty() && part == "wifi"))
                status = "unsupported";
            components << component(part, entry.value("name").toString().isEmpty() ? device.value("name").toString() : entry.value("name").toString(),
                                   device.value("id").toString(), status, entry);
            for (const QVariant &k : entry.value("kexts").toList())
                addKext(&kexts, &seenKexts, kextDb, k.toString(), part);
            if (entry.contains("kext"))
                addKext(&kexts, &seenKexts, kextDb, entry.value("kext").toString(), part);
            if (status == "unsupported" && part == "wifi")
                for (const QVariant &b : db.value("blockers").toList())
                    if (b.toMap().value("match") == "realtek-wifi"
                        && device.value("vendor").toString().compare(b.toMap().value("vendor").toString(), Qt::CaseInsensitive) == 0)
                        blockers << QVariantMap{{"severity", "warning"}, {"pt", b.toMap().value("message_pt")}, {"en", b.toMap().value("message_en")}};
        }
    };
    network("wifi", "wifi");
    network("ethernet", "ethernet");

    int audioLayout = 0;
    for (const QVariant &value : scan.value("audio").toList()) {
        const QVariantMap audio = value.toMap();
        QVariantMap entry;
        for (const QVariant &c : db.value("audioCodecs").toList())
            if (c.toMap().value("codec").toString().compare(audio.value("codec").toString(), Qt::CaseInsensitive) == 0)
                entry = c.toMap();
        if (audio.value("codec").toString().startsWith("ALC") || !entry.isEmpty()) {
            components << component("audio", audio.value("full").toString().isEmpty() ? audio.value("codec").toString() : audio.value("full").toString(),
                                   audio.value("id").toString(), entry.isEmpty() ? "partial" : "kext", entry);
            addKext(&kexts, &seenKexts, kextDb, "AppleALC", "audio");
            // The first known layout-id for the codec; alcid= sets it in NVRAM.
            const QVariantList layouts = entry.value("layouts").toList();
            if (audioLayout == 0 && !layouts.isEmpty())
                audioLayout = layouts.first().toInt();
        }
    }

    // Laptop and storage helpers.
    addKext(&kexts, &seenKexts, kextDb, "NVMeFix", "NVMe power");
    if (laptop) {
        addKext(&kexts, &seenKexts, kextDb, "VoodooPS2Controller", "keyboard/trackpad");
        addKext(&kexts, &seenKexts, kextDb, "ECEnabler", "battery");
        addKext(&kexts, &seenKexts, kextDb, "BrightnessKeys", "brightness keys");
    }

    // The ceiling, the SMBIOS and the overall verdict.
    const QVariantMap maxMacos = macosForCap(db.value("macos").toList(), cap);
    // Tahoe doesn't accept some SMBIOS; the database lists what it does.
    QString verdict = "good";
    QString verdictText;
    bool fatal = false;
    for (const QVariant &b : blockers)
        if (b.toMap().value("severity") == "fatal")
            fatal = true;
    const bool needDisplay = !laptop;
    if (fatal || (needDisplay && !anyGpuWorks)) {
        verdict = "unsupported";
        verdictText = QObject::tr("This computer can't run macOS as it is — see what's blocking below.");
    } else if (cpuEntry.isEmpty()) {
        verdict = "limited";
        verdictText = QObject::tr("It may work, but the processor isn't in the database, so treat the result as a starting point.");
    } else {
        int warnings = 0;
        for (const QVariant &b : blockers)
            if (b.toMap().value("severity") == "warning")
                ++warnings;
        verdict = warnings == 0 ? "great" : "good";
        verdictText = warnings == 0
            ? QObject::tr("Looks fully compatible. Build the EFI below and install.")
            : QObject::tr("Compatible, with a few things to know (Wi-Fi or graphics). See the notes below.");
    }

    // Boot arguments for the platform, with the detected audio layout folded
    // into alcid= so sound works without the user editing anything.
    const QVariantMap quirks = db.value("quirks").toMap();
    QString bootArgs = quirks.value(config).toMap().value("bootArgs").toString();
    if (bootArgs.isEmpty())
        bootArgs = QStringLiteral("-v keepsyms=1 debug=0x100");
    if (audioLayout > 0) {
        static const QRegularExpression alcid(QStringLiteral("alcid=\\d+"));
        if (bootArgs.contains(alcid))
            bootArgs.replace(alcid, QStringLiteral("alcid=%1").arg(audioLayout));
        else
            bootArgs += QStringLiteral(" alcid=%1").arg(audioLayout);
    }

    return {{"machine", QVariantMap{{"type", machine.value("type")}, {"product", machine.value("product")}, {"board", machine.value("board")}}},
            {"cpu", cpuLine},
            {"components", components},
            {"blockers", blockers},
            {"kexts", kexts},
            {"maxMacos", maxMacos},
            {"smbios", smbios},
            {"config", config},
            {"bootArgs", bootArgs},
            {"audioLayout", audioLayout},
            {"amd", amd},
            {"cores", cpu.value("cores")},
            {"verdict", verdict},
            {"verdictText", verdictText}};
}
