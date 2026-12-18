#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

// Recovering a forgotten password for a file the user owns, by trying a
// dictionary of likely candidates (their own hint words, a built-in list of
// common passwords, and whatever system wordlist exists), with John the
// Ripper mangling each into its common variations. This is for your own
// locked files; it is slow by design and tries likely words, not every
// possible password.
namespace PasswordTools {

using Progress = std::function<void(qint64 tried, qint64 total)>;

// The kind of file, and the *2john tool that reads its hash.
struct Kind {
    QString name;       // "PDF", "Word", shown to the user
    QString extractor;  // the found path of pdf2john, office2john, …
    bool supported;     // a locked type we have a tool for
};
Kind identify(const QString &file);

// Whether john and at least one extractor are installed.
bool available();

struct Outcome {
    bool ok = false;        // the run completed (found or not)
    bool found = false;
    QString password;
    QString error;
    qint64 tried = 0;
};

// Extracts the file's hash, builds the dictionary from hintWords and the
// built-in and system lists, and runs john with its rules. workDir is a
// private writable folder. Calls progress as it goes; stops when cancelled.
Outcome recover(const QString &file, const QStringList &hintWords, const QString &workDir,
                const std::atomic_bool &cancelled, const Progress &progress);

// Parses "password (filename)" from john's cracked-password output.
QString parseCracked(const QString &johnOutput);

// Protection that locks *editing* without locking *opening*: an Excel sheet
// or workbook, a Word editing restriction, a PowerPoint change lock, or a
// VBA project password. None of these needs cracking — the file is not
// encrypted, only marked read-only — so the protection is removed outright
// on a copy, instantly. Only the modern Office family (.xlsx, .docx, .pptx
// and their macro forms), which is a zip of XML, is handled; a password
// that truly encrypts the file goes through recover() instead.
struct Protection {
    QStringList what;        // human list: "Excel sheet", "VBA project", …
    bool removable = false;  // unlock() can strip it
    QString note;            // why it was not detected or cannot be removed
};
Protection detectProtection(const QString &file);

// Whether the zip tools unlock() needs are installed.
bool canUnlock();

// Writes an unlocked copy to outPath: the same file with every editing
// protection stripped. The original is only read.
Outcome unlock(const QString &file, const QString &outPath,
               const std::atomic_bool &cancelled, const Progress &progress);
}
