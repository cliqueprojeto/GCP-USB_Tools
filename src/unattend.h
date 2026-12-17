#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// An autounattend.xml for Windows Setup that answers only what the user
// chose, the way Rufus does, and leaves every other question to Setup.
// Each setting is written for x86, x64 (amd64) and arm64 alike: Setup reads
// the components for its own architecture and ignores the others.
namespace Unattend {

struct Options {
    bool bypassRequirements = false;  // TPM 2.0, Secure Boot, 4 GB RAM, CPU, storage
    bool bypassOnlineAccount = false; // allow a local account during setup
    QString localAccount;             // create this local administrator, empty: none
    bool skipPrivacy = false;         // answer the data collection questions with "no"
    QString locale;                   // e.g. "pt-BR": language, region and keyboard
    bool disableBitLocker = false;    // prevent automatic device encryption
    QStringList wingetApps;           // installed by winget at the first sign-in

    bool any() const {
        return bypassRequirements || bypassOnlineAccount || !localAccount.isEmpty() || skipPrivacy
            || !locale.isEmpty() || disableBitLocker || !wingetApps.isEmpty();
    }
};

QByteArray build(const Options &options);

// Where the app script lands on the installed system, through the stick's
// sources/$OEM$/$$ folder, which Setup copies into C:\Windows.
inline constexpr const char *appsScriptOnStick = "sources/$OEM$/$$/Setup/Scripts/gcp-apps.ps1";

// The PowerShell script that waits for winget, installs each app quietly and
// logs to C:\Windows\Setup\Scripts\gcp-apps.log.
QByteArray appsScript(const QStringList &wingetIds);

// Windows keyboard layout for a locale: "pt-BR" → "0416:00010416" (ABNT2).
QString inputLocale(const QString &locale);
}
