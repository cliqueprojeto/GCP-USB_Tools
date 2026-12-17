#include "osdetect.h"

#include <QRegularExpression>

namespace {

struct Family {
    const char *id;
    const char *name;
    const char *pattern;  // matched against "label filename", case-insensitive
};

// Order matters: the more specific names come before the ones they contain.
const Family families[] = {
    {"windows", "Windows", R"(cccoma_|cpba_|ccsa_|cena_|j_ccsa|cpra_|sss_x64|gsp1rm|esd-iso|\bwin(dows)?[ _-]?(7|8|10|11|server)|\bwin1[01]\b|windows)"},
    {"kubuntu", "Kubuntu", R"(kubuntu)"},
    {"xubuntu", "Xubuntu", R"(xubuntu)"},
    {"lubuntu", "Lubuntu", R"(lubuntu)"},
    {"popos", "Pop!_OS", R"(pop[-_ !]?os)"},
    {"mint", "Linux Mint", R"(\bmint\b|linuxmint)"},
    {"zorin", "Zorin OS", R"(zorin)"},
    {"elementary", "elementary OS", R"(elementary)"},
    {"ubuntu", "Ubuntu", R"(ubuntu)"},
    {"kali", "Kali Linux", R"(kali)"},
    {"debian", "Debian", R"(debian)"},
    {"fedora", "Fedora", R"(fedora)"},
    {"rhel", "Red Hat / Rocky / Alma", R"(rhel|rocky|almalinux|centos)"},
    {"opensuse", "openSUSE", R"(opensuse|suse)"},
    {"manjaro", "Manjaro", R"(manjaro)"},
    {"endeavour", "EndeavourOS", R"(endeavour)"},
    {"biglinux", "BigLinux", R"(biglinux)"},
    {"omarchy", "Omarchy", R"(omarchy)"},
    {"cachyos", "CachyOS", R"(cachyos)"},
    {"arch", "Arch Linux", R"(\barch(linux)?[_-]|archlinux|^arch_)"},
    {"nixos", "NixOS", R"(nixos)"},
    {"tails", "Tails", R"(\btails\b)"},
    {"proxmox", "Proxmox VE", R"(proxmox|\bpve\b)"},
    {"truenas", "TrueNAS", R"(truenas)"},
    {"raspios", "Raspberry Pi OS", R"(raspios|raspberry)"},
    {"freebsd", "FreeBSD", R"(freebsd)"},
    {"clonezilla", "Clonezilla", R"(clonezilla)"},
    {"gparted", "GParted Live", R"(gparted)"},
    {"hirens", "Hiren's BootCD", R"(hiren)"},
    {"memtest", "Memtest86+", R"(memtest)"},
    {"macos", "macOS", R"(basesystem|install ?macos|macos|monterey|ventura|sonoma|sequoia|tahoe)"},
    {"chromeos", "ChromeOS Flex", R"(chromeos|chrome os)"},
};

QString archFrom(const QString &text) {
    static const QRegularExpression arm(R"((arm64|aarch64|\ba64\b|_arm\b|armhf))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression x64(R"((x64|x86[_-]64|amd64|\bx64fre|64[- ]?bit))", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression x86(R"((x86fre|\bx86\b|i[3-6]86|32[- ]?bit|_x32))", QRegularExpression::CaseInsensitiveOption);
    if (arm.match(text).hasMatch())
        return "arm64";
    if (x64.match(text).hasMatch())
        return "x64";
    if (x86.match(text).hasMatch())
        return "x86";
    return {};
}

// "Ubuntu 24.04", "Fedora 41": the first version-looking number in the name.
QString versionFrom(const QString &text) {
    static const QRegularExpression version(R"((?:^|[^0-9.])(\d{1,2}(?:\.\d{1,2}){0,2})(?:[^0-9]|$))");
    const auto match = version.match(text);
    return match.hasMatch() ? match.captured(1) : QString();
}

} // namespace

QVariantMap OsDetect::fromNames(const QString &volumeLabel, const QString &fileName) {
    const QString text = (volumeLabel + " " + fileName).toLower();
    QVariantMap result{{"os", "unknown"}, {"osName", ""}, {"arch", archFrom(text)}, {"language", ""}};
    for (const Family &family : families) {
        if (!QRegularExpression(family.pattern, QRegularExpression::CaseInsensitiveOption).match(text).hasMatch())
            continue;
        result.insert("os", family.id);
        QString name = family.name;
        if (QString(family.id) == "windows") {
            static const QRegularExpression edition(R"(win(?:dows)?[ _-]?(11|10|8\.1|8|7|server[ _-]?20\d\d))", QRegularExpression::CaseInsensitiveOption);
            const auto match = edition.match(fileName);
            name = match.hasMatch() ? "Windows " + match.captured(1).replace('_', ' ').replace('-', ' ')
                                         .replace("server", "Server", Qt::CaseInsensitive)
                                    : QStringLiteral("Windows 10/11");
            // Microsoft media labels carry the language: CCCOMA_X64FRE_PT-BR_DV9.
            static const QRegularExpression language(R"(fre_([a-z]{2}-[a-z]{2})_)", QRegularExpression::CaseInsensitiveOption);
            const auto lang = language.match(volumeLabel);
            if (lang.hasMatch()) {
                const QString code = lang.captured(1);
                result.insert("language", code.left(2).toLower() + "-" + code.mid(3).toUpper());
            }
        } else if (QString(family.id) != "macos") {
            const QString version = versionFrom(fileName.isEmpty() ? volumeLabel : fileName);
            if (!version.isEmpty())
                name += " " + version;
        }
        result.insert("osName", name);
        return result;
    }
    return result;
}

QVariantMap OsDetect::refine(const QVariantMap &guess, const QStringList &entries) {
    QVariantMap result = guess;
    QStringList lower;
    for (const QString &entry : entries)
        lower << entry.toLower().remove(QRegularExpression("^\\./"));
    auto has = [&](const QString &needle) {
        for (const QString &entry : lower)
            if (entry.startsWith(needle) || entry.contains("/" + needle))
                return true;
        return false;
    };
    if (result.value("arch").toString().isEmpty()) {
        if (has("efi/boot/bootx64.efi"))
            result.insert("arch", "x64");
        else if (has("efi/boot/bootaa64.efi"))
            result.insert("arch", "arm64");
        else if (has("efi/boot/bootia32.efi"))
            result.insert("arch", "x86");
    }
    if (result.value("os").toString() == "unknown") {
        QString id, name;
        if (has("sources/install.wim") || has("sources/install.esd") || has("bootmgr"))
            id = "windows", name = "Windows";
        else if (has("casper/"))
            id = "ubuntu", name = "Ubuntu";
        else if (has("liveos/"))
            id = "fedora", name = "Fedora";
        else if (has("arch/boot/"))
            id = "arch", name = "Arch Linux";
        else if (has("live/vmlinuz"))
            id = "debian", name = "Debian";
        else if (has("boot/vmlinuz") || has("isolinux/") || has("boot/grub/"))
            id = "linux", name = "Linux";
        if (!id.isEmpty()) {
            result.insert("os", id);
            result.insert("osName", name);
        }
    }
    return result;
}
