// Native hardware scan on macOS (compiled only on macOS; see macos/CMakeLists.txt).
#include "hwscan.h"

#import <IOKit/IOKitLib.h>
#import <CoreFoundation/CoreFoundation.h>

#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <sys/sysctl.h>

namespace {

QString sysctlString(const char *name) {
    size_t size = 0;
    if (sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0)
        return {};
    QByteArray buffer(int(size), 0);
    if (sysctlbyname(name, buffer.data(), &size, nullptr, 0) != 0)
        return {};
    return QString::fromUtf8(buffer.constData()).trimmed();
}

int sysctlInt(const char *name) {
    int value = 0;
    size_t size = sizeof(value);
    if (sysctlbyname(name, &value, &size, nullptr, 0) != 0)
        return 0;
    return value;
}

// A 4-byte IOKit CFData property (vendor-id, device-id, class-code) as a 32-bit
// little-endian number; the ids live in the low 16 bits.
quint32 dataWord(io_registry_entry_t entry, CFStringRef key) {
    quint32 result = 0;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (value) {
        if (CFGetTypeID(value) == CFDataGetTypeID()) {
            const CFDataRef data = static_cast<CFDataRef>(value);
            const CFIndex length = CFDataGetLength(data);
            const UInt8 *bytes = CFDataGetBytePtr(data);
            for (CFIndex i = 0; i < length && i < 4; ++i)
                result |= quint32(bytes[i]) << (8 * i);
        } else if (CFGetTypeID(value) == CFNumberGetTypeID()) {
            CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &result);
        }
        CFRelease(value);
    }
    return result;
}

QString hex4(quint32 v) { return QString("%1").arg(v & 0xFFFF, 4, 16, QChar('0')); }

QString ioString(io_registry_entry_t entry, CFStringRef key) {
    QString out;
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (value) {
        if (CFGetTypeID(value) == CFDataGetTypeID()) {
            const CFDataRef data = static_cast<CFDataRef>(value);
            out = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)),
                                    int(CFDataGetLength(data))).trimmed();
            out.remove(QChar('\0'));
        } else if (CFGetTypeID(value) == CFStringGetTypeID()) {
            const CFStringRef s = static_cast<CFStringRef>(value);
            char buffer[256];
            if (CFStringGetCString(s, buffer, sizeof buffer, kCFStringEncodingUTF8))
                out = QString::fromUtf8(buffer).trimmed();
        }
        CFRelease(value);
    }
    return out;
}

void readPci(QVariantList *gpus, QVariantList *wifi, QVariantList *ethernet) {
    io_iterator_t it = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOPCIDevice"), &it) != KERN_SUCCESS)
        return;
    for (io_registry_entry_t entry = IOIteratorNext(it); entry; entry = IOIteratorNext(it)) {
        const quint32 classCode = dataWord(entry, CFSTR("class-code"));
        const quint32 topClass = (classCode >> 16) & 0xFF;
        const quint32 subClass = (classCode >> 8) & 0xFF;
        if (topClass == 0x03 || topClass == 0x02) {
            const QString vendor = hex4(dataWord(entry, CFSTR("vendor-id")));
            const QString device = hex4(dataWord(entry, CFSTR("device-id")));
            QString name = ioString(entry, CFSTR("model"));
            if (name.isEmpty())
                name = vendor + ":" + device;
            const QVariantMap item{{"vendor", vendor}, {"device", device},
                                   {"id", vendor + ":" + device}, {"name", name}};
            if (topClass == 0x03)
                *gpus << item;
            else if (subClass == 0x80)
                *wifi << item;
            else if (subClass == 0x00)
                *ethernet << item;
        }
        IOObjectRelease(entry);
    }
    IOObjectRelease(it);
}

} // namespace

QVariantMap HwScan::scan() {
    QVariantMap cpu{{"vendor", "intel"}, {"family", 0}, {"model", sysctlInt("machdep.cpu.model")},
                    {"name", sysctlString("machdep.cpu.brand_string")},
                    {"cores", sysctlInt("hw.physicalcpu")}, {"threads", sysctlInt("hw.logicalcpu")}};
    cpu["family"] = sysctlInt("machdep.cpu.family");
    const QString brand = cpu.value("name").toString();
    if (brand.contains("AMD", Qt::CaseInsensitive))
        cpu["vendor"] = "amd";
    cpu["modelHex"] = QStringLiteral("0x%1").arg(cpu.value("model").toInt(), 0, 16);

    const QString model = sysctlString("hw.model");
    const bool laptop = model.contains("Book", Qt::CaseInsensitive);

    QVariantList gpus, wifi, ethernet;
    readPci(&gpus, &wifi, &ethernet);

    return {{"cpu", cpu}, {"gpus", gpus}, {"wifi", wifi}, {"ethernet", ethernet},
            {"bluetooth", QVariantList{}}, {"audio", QVariantList{}},
            {"machine", QVariantMap{{"type", laptop ? "laptop" : "desktop"}, {"product", model},
                                    {"board", model}, {"vendor", "Apple"}, {"bios", ""}}}};
}

QVariantMap HwScan::parseLspciLine(const QString &) { return {}; }
