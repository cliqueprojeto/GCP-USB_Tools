#include "unattend.h"

#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <QXmlStreamWriter>

namespace {

const QStringList architectures{"amd64", "x86", "arm64"};

void component(QXmlStreamWriter &xml, const QString &name, const QString &arch) {
    xml.writeStartElement("component");
    xml.writeAttribute("name", name);
    xml.writeAttribute("processorArchitecture", arch);
    xml.writeAttribute("publicKeyToken", "31bf3856ad364e35");
    xml.writeAttribute("language", "neutral");
    xml.writeAttribute("versionScope", "nonSxS");
}

// RunSynchronous commands for a pass, numbered from 1 as Setup requires.
void commands(QXmlStreamWriter &xml, const QString &listName, const QString &itemName, const QStringList &lines) {
    xml.writeStartElement(listName);
    xml.writeAttribute("wcm:action", "add");
    int order = 1;
    for (const QString &line : lines) {
        xml.writeStartElement(itemName);
        xml.writeAttribute("wcm:action", "add");
        xml.writeTextElement("Order", QString::number(order++));
        xml.writeTextElement("Path", line);
        xml.writeEndElement();
    }
    xml.writeEndElement();
}

QString reg(const QString &key, const QString &value, int data = 1) {
    return QStringLiteral("reg add \"%1\" /v %2 /t REG_DWORD /d %3 /f").arg(key, value).arg(data);
}

} // namespace

QString Unattend::inputLocale(const QString &locale) {
    static const QMap<QString, QString> layouts{
        {"pt-BR", "0416:00010416"}, {"pt-PT", "0816:00000816"}, {"en-US", "0409:00000409"},
        {"en-GB", "0809:00000809"}, {"es-ES", "0c0a:0000040a"}, {"es-MX", "080a:0000080a"},
        {"fr-FR", "040c:0000040c"}, {"de-DE", "0407:00000407"}, {"it-IT", "0410:00000410"},
        {"da-DK", "0406:00000406"},
    };
    return layouts.value(locale, locale);
}

QByteArray Unattend::build(const Options &options) {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("unattend");
    xml.writeDefaultNamespace("urn:schemas-microsoft-com:unattend");
    xml.writeNamespace("http://schemas.microsoft.com/WMIConfig/2002/State", "wcm");

    // windowsPE: Setup checks the hardware here, so the bypass keys go first.
    if (options.bypassRequirements) {
        xml.writeStartElement("settings");
        xml.writeAttribute("pass", "windowsPE");
        const QString lab = "HKLM\\SYSTEM\\Setup\\LabConfig";
        for (const QString &arch : architectures) {
            component(xml, "Microsoft-Windows-Setup", arch);
            xml.writeStartElement("UserData");
            xml.writeStartElement("ProductKey");
            xml.writeTextElement("WillShowUI", "OnError");
            xml.writeEndElement();
            xml.writeEndElement();
            commands(xml, "RunSynchronous", "RunSynchronousCommand",
                     {reg(lab, "BypassTPMCheck"), reg(lab, "BypassSecureBootCheck"), reg(lab, "BypassRAMCheck"),
                      reg(lab, "BypassCPUCheck"), reg(lab, "BypassStorageCheck")});
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    // specialize: machine settings applied before the first start.
    QStringList specialize;
    if (options.bypassOnlineAccount)
        specialize << reg("HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\OOBE", "BypassNRO");
    if (options.disableBitLocker)
        specialize << reg("HKLM\\SYSTEM\\CurrentControlSet\\Control\\BitLocker", "PreventDeviceEncryption");
    if (!specialize.isEmpty()) {
        xml.writeStartElement("settings");
        xml.writeAttribute("pass", "specialize");
        for (const QString &arch : architectures) {
            component(xml, "Microsoft-Windows-Deployment", arch);
            commands(xml, "RunSynchronous", "RunSynchronousCommand", specialize);
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    // oobeSystem: the first-run questions.
    const bool oobe = options.bypassOnlineAccount || !options.localAccount.isEmpty() || options.skipPrivacy
                      || !options.locale.isEmpty() || !options.wingetApps.isEmpty();
    if (oobe) {
        xml.writeStartElement("settings");
        xml.writeAttribute("pass", "oobeSystem");
        for (const QString &arch : architectures) {
            if (!options.locale.isEmpty()) {
                component(xml, "Microsoft-Windows-International-Core", arch);
                xml.writeTextElement("InputLocale", inputLocale(options.locale));
                xml.writeTextElement("SystemLocale", options.locale);
                xml.writeTextElement("UILanguage", options.locale);
                xml.writeTextElement("UserLocale", options.locale);
                xml.writeEndElement();
            }
            component(xml, "Microsoft-Windows-Shell-Setup", arch);
            xml.writeStartElement("OOBE");
            if (options.skipPrivacy)
                xml.writeTextElement("ProtectYourPC", "3");
            if (options.bypassOnlineAccount || !options.localAccount.isEmpty())
                xml.writeTextElement("HideOnlineAccountScreens", "true");
            xml.writeEndElement();
            if (!options.localAccount.isEmpty()) {
                // A blank password that Windows asks to change at the first sign-in.
                xml.writeStartElement("UserAccounts");
                xml.writeStartElement("LocalAccounts");
                xml.writeStartElement("LocalAccount");
                xml.writeAttribute("wcm:action", "add");
                xml.writeTextElement("Name", options.localAccount);
                xml.writeTextElement("DisplayName", options.localAccount);
                xml.writeTextElement("Group", "Administrators");
                xml.writeStartElement("Password");
                xml.writeTextElement("Value", "");
                xml.writeTextElement("PlainText", "true");
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
                xml.writeEndElement();
            }
            QStringList firstLogon;
            if (!options.localAccount.isEmpty())
                firstLogon << QStringLiteral("net user \"%1\" /logonpasswordchg:yes").arg(options.localAccount)
                           << "net accounts /maxpwage:unlimited";
            if (!options.wingetApps.isEmpty())
                firstLogon << "powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Minimized -File C:\\Windows\\Setup\\Scripts\\gcp-apps.ps1";
            if (!firstLogon.isEmpty()) {
                xml.writeStartElement("FirstLogonCommands");
                int order = 1;
                for (const QString &line : firstLogon) {
                    xml.writeStartElement("SynchronousCommand");
                    xml.writeAttribute("wcm:action", "add");
                    xml.writeTextElement("Order", QString::number(order++));
                    xml.writeTextElement("CommandLine", line);
                    xml.writeEndElement();
                }
                xml.writeEndElement();
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    xml.writeEndElement();
    xml.writeEndDocument();
    return out;
}

QByteArray Unattend::appsScript(const QStringList &wingetIds) {
    QStringList quoted;
    for (const QString &id : wingetIds) {
        // winget ids are letters, digits, dots, dashes and pluses; anything
        // else would not be an id, and must not reach the script.
        QString clean = id;
        clean.remove(QRegularExpression("[^A-Za-z0-9._+-]"));
        if (!clean.isEmpty())
            quoted << "'" + clean + "'";
    }
    QString script = QStringLiteral(
        "# GCP-USB-TOOLS: installs the chosen apps at the first sign-in.\r\n"
        "$log = 'C:\\Windows\\Setup\\Scripts\\gcp-apps.log'\r\n"
        "$apps = @(%1)\r\n"
        "Start-Transcript -Path $log -Append | Out-Null\r\n"
        "# winget arrives with App Installer a few minutes after the first sign-in.\r\n"
        "for ($i = 0; $i -lt 60 -and -not (Get-Command winget -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Seconds 10 }\r\n"
        "if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Write-Output 'winget not available'; Stop-Transcript; exit 1 }\r\n"
        "# Wait for the network, then install each app quietly.\r\n"
        "for ($i = 0; $i -lt 60 -and -not (Test-Connection -ComputerName 1.1.1.1 -Count 1 -Quiet); $i++) { Start-Sleep -Seconds 10 }\r\n"
        "foreach ($app in $apps) {\r\n"
        "  Write-Output \"Installing $app\"\r\n"
        "  winget install --id $app --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity\r\n"
        "}\r\n"
        "Stop-Transcript | Out-Null\r\n").arg(quoted.join(", "));
    return script.toUtf8();
}
