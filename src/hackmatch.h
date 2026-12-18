#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

// Cross-references a hardware scan (HwScan::scan) against the compatibility
// database (data/hackdb.json, embedded) and says, for this machine, the
// highest macOS it can run, the SMBIOS to use, which parts work, need a kext
// or have no driver, and what would block the install. It reports what the
// database holds; where the database marks something low-confidence, the
// report passes that caution on.
namespace HackMatch {

// Loads the embedded database once. Returns an empty map if it can't be read.
QVariantMap database();

// report:
//   machine {type, product}
//   cpu {name, codename, vendor, supported, maxMacos, smbios, config, note}
//   components [{part cpu|gpu|wifi|ethernet|bluetooth|audio, name, id,
//                status native|kext|manual|partial|unsupported, support,
//                kexts[], maxMacos, note, confidence}]
//   blockers [{severity fatal|warning, message}]
//   kexts [{name, repo, bundles[], reason}]
//   maxMacos {id, name}         the highest everything allows
//   smbios                       recommended model
//   acpiPlatform, bootArgs, quirksConfig
//   verdict great|good|limited|unsupported, verdictText
QVariantMap evaluate(const QVariantMap &scan, const QVariantMap &db);
}
