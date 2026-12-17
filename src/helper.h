#pragma once

#include <QStringList>

// The part of the app that runs as root, started by the window through
// pkexec as `gcp-usb-tools --helper <operation> [options]`. It speaks to the
// window in lines on stdout:
//   STAGE <code>             what it is doing now (see Backend::stageText)
//   PROGRESS <done> <total>  bytes; total 0 means unknown
//   ERROR <message>          and exits 1
//   DONE                     and exits 0
// A line "cancel" on stdin, or stdin closing, stops it at the next block.
//
// It checks the target itself, whatever the window said: a whole disk, not
// the one the running system is on, and removable unless --allow-internal.
namespace Helper {
int run(const QStringList &arguments);

// Copies everything from one descriptor to another in blocks, hashing what
// passes through and reporting progress; the core of writing and backing up,
// kept apart so tests can drive it with plain files.
struct CopyResult {
    bool ok = false;
    bool cancelled = false;
    qint64 bytes = 0;
    QByteArray sha256;
    QString error;
};
CopyResult copyStream(int in, int out, qint64 total, bool (*cancelled)(), void (*progress)(qint64, qint64));
}
