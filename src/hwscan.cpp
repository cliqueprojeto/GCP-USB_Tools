#include "hwscan.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QVariantList>

namespace {

QString readFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

// /sys stores PCI ids as "0x1002"; the database uses bare "1002".
QString bareId(const QString &sysValue) {
    QString value = sysValue.trimmed();
    if (value.startsWith("0x"))
        value = value.mid(2);
    return value.toLower();
}

QVariantMap readCpu() {
    QVariantMap cpu{{"vendor", "other"}, {"family", 0}, {"model", 0}, {"modelHex", ""}, {"name", ""},
                    {"cores", 0}, {"threads", 0}};
    const QString info = readFile("/proc/cpuinfo");
    int threads = 0;
    int physical = 0;
    for (const QString &line : info.split('\n')) {
        const QString key = line.section(':', 0, 0).trimmed();
        const QString value = line.section(':', 1).trimmed();
        if (key == "vendor_id" && cpu.value("vendor") == "other")
            cpu["vendor"] = value.contains("Intel") ? "intel" : value.contains("AMD") ? "amd" : "other";
        else if (key == "cpu family" && cpu.value("family") == 0)
            cpu["family"] = value.toInt();
        else if (key == "model" && cpu.value("model") == 0)
            cpu["model"] = value.toInt();
        else if (key == "model name" && cpu.value("name").toString().isEmpty())
            cpu["name"] = value;
        else if (key == "cpu cores" && physical == 0)
            physical = value.toInt();        // physical cores per socket
        else if (key == "processor")
            ++threads;                        // one line per logical thread
    }
    // AMD's cpuid patch needs the physical core count; fall back to threads.
    cpu["cores"] = physical > 0 ? physical : threads;
    cpu["threads"] = threads;
    cpu["modelHex"] = QStringLiteral("0x%1").arg(cpu.value("model").toInt(), 0, 16).toUpper().replace("0X", "0x");
    return cpu;
}

// What kind of device a PCI class code is: 0x0300/0x0380 display, 0x0280
// network (Wi-Fi), 0x0200 Ethernet.
QString pciKind(const QString &classCode) {
    const QString c = classCode.left(6);
    if (c.startsWith("0x03"))
        return "gpu";
    if (c == "0x0280")
        return "wifi";
    if (c == "0x0200")
        return "ethernet";
    return {};
}

// Human names come from lspci; fall back to the bare id when it's missing.
QHash<QString, QString> pciNames() {
    QHash<QString, QString> names;
    QProcess lspci;
    lspci.start("lspci", {"-D", "-nn"});
    if (!lspci.waitForFinished(8000))
        return names;
    static const QRegularExpression line(R"(^(\S+)\s+[^:]+:\s+(.*)\s+\[([0-9a-f]{4}):([0-9a-f]{4})\])");
    for (const QString &text : QString::fromUtf8(lspci.readAllStandardOutput()).split('\n')) {
        const auto match = line.match(text);
        if (match.hasMatch())
            names.insert(match.captured(3) + ":" + match.captured(4), match.captured(2).trimmed());
    }
    return names;
}

QVariantList readPci(QVariantList *gpus, QVariantList *wifi, QVariantList *ethernet) {
    const QHash<QString, QString> names = pciNames();
    QVariantList all;
    for (const QFileInfo &device : QDir("/sys/bus/pci/devices").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = device.filePath();
        const QString kind = pciKind(readFile(path + "/class"));
        if (kind.isEmpty())
            continue;
        const QString vendor = bareId(readFile(path + "/vendor"));
        const QString dev = bareId(readFile(path + "/device"));
        const QString id = vendor + ":" + dev;
        // A GPU on its own bridge (not bus 0000:00) is usually a discrete card.
        const bool discrete = kind == "gpu" && !device.fileName().startsWith("0000:00:");
        QVariantMap entry{{"vendor", vendor}, {"device", dev}, {"id", id},
                          {"name", names.value(id, id)}, {"discrete", discrete}};
        if (kind == "gpu")
            *gpus << entry;
        else if (kind == "wifi")
            *wifi << entry;
        else if (kind == "ethernet")
            *ethernet << entry;
        all << entry;
    }
    return all;
}

QVariantList readBluetooth() {
    QVariantList devices;
    for (const QFileInfo &usb : QDir("/sys/bus/usb/devices").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = usb.filePath();
        // Bluetooth is USB class 0xE0 (wireless), subclass 0x01.
        if (readFile(path + "/bDeviceClass") != "e0")
            continue;
        const QString vendor = readFile(path + "/idVendor").toLower();
        const QString dev = readFile(path + "/idProduct").toLower();
        if (vendor.isEmpty())
            continue;
        devices << QVariantMap{{"vendor", vendor}, {"device", dev}, {"id", vendor + ":" + dev},
                               {"name", readFile(path + "/product").isEmpty() ? vendor + ":" + dev : readFile(path + "/product")}};
    }
    return devices;
}

QVariantList readAudio() {
    QVariantList codecs;
    static const QRegularExpression codecLine(R"(Codec:\s*(.+))");
    static const QRegularExpression vendorLine(R"(Vendor Id:\s*0x([0-9a-f]{8}))");
    for (const QFileInfo &card : QDir("/proc/asound").entryInfoList({"card*"}, QDir::Dirs)) {
        for (const QFileInfo &codec : QDir(card.filePath()).entryInfoList({"codec#*"}, QDir::Files)) {
            const QString text = readFile(codec.filePath());
            const auto name = codecLine.match(text);
            const auto vendor = vendorLine.match(text);
            if (!name.hasMatch())
                continue;
            const QString id = vendor.hasMatch() ? vendor.captured(1) : QString();
            // The codec name as the database keys it: "ALC257" out of "Realtek ALC257".
            static const QRegularExpression alc(R"(([A-Z]{2,}\d{2,}[A-Z]?))");
            const auto shortName = alc.match(name.captured(1));
            codecs << QVariantMap{{"codec", shortName.hasMatch() ? shortName.captured(1) : name.captured(1).trimmed()},
                                  {"full", name.captured(1).trimmed()},
                                  {"vendor", id.left(4)}, {"id", id}};
        }
    }
    return codecs;
}

QVariantMap readMachine() {
    const QString dmi = "/sys/class/dmi/id/";
    const int chassis = readFile(dmi + "chassis_type").toInt();
    // SMBIOS chassis types 8–14 and 30–32 are portable (laptop, notebook, tablet).
    const bool laptop = (chassis >= 8 && chassis <= 14) || (chassis >= 30 && chassis <= 32);
    return {{"type", laptop ? "laptop" : "desktop"},
            {"product", readFile(dmi + "product_name")},
            {"board", readFile(dmi + "board_name")},
            {"vendor", readFile(dmi + "sys_vendor")},
            {"bios", readFile(dmi + "bios_version")}};
}

} // namespace

QVariantMap HwScan::scan() {
    QVariantList gpus, wifi, ethernet;
    readPci(&gpus, &wifi, &ethernet);
    return {{"cpu", readCpu()}, {"gpus", gpus}, {"wifi", wifi}, {"ethernet", ethernet},
            {"bluetooth", readBluetooth()}, {"audio", readAudio()}, {"machine", readMachine()}};
}

QVariantMap HwScan::parseLspciLine(const QString &line) {
    // -D -nn -mm: `0000:00:02.0 "VGA..." "Intel..." "Device" -r0c "..." "..."`
    static const QRegularExpression fields(R"(^(\S+)\s+"([^"]*)\s\[([0-9a-f]{4})\]"\s+"[^"]*\[([0-9a-f]{4})\]"\s+"[^"]*\[([0-9a-f]{4})\]")");
    const auto match = fields.match(line);
    if (!match.hasMatch())
        return {};
    return {{"slot", match.captured(1)}, {"class", match.captured(3)},
            {"vendor", match.captured(4)}, {"device", match.captured(5)}};
}
