#include "passwordtools.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QDirIterator>
#include <QObject>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace {

QString find(const QString &name) {
    const QString inPath = QStandardPaths::findExecutable(name);
    if (!inPath.isEmpty())
        return inPath;
    // The *2john scripts are not always on PATH; John keeps them here.
    for (const char *dir : {"/usr/share/john", "/usr/lib/john", "/usr/libexec/john"})
        for (const char *suffix : {"", ".py", ".pl"})
            if (QFileInfo::exists(QString(dir) + "/" + name + suffix))
                return QString(dir) + "/" + name + suffix;
    return {};
}

// How to read the hash out of each locked file type.
QString extractorFor(const QString &suffix, QString *name) {
    static const QList<std::tuple<QStringList, QString, QString>> kinds{
        {{"pdf"}, "PDF", "pdf2john"},
        {{"doc", "docx", "docm"}, "Word", "office2john"},
        {{"xls", "xlsx", "xlsm"}, "Excel", "office2john"},
        {{"ppt", "pptx", "pptm"}, "PowerPoint", "office2john"},
        {{"odt", "ods", "odp"}, "LibreOffice", "libreoffice2john"},
        {{"zip"}, "ZIP", "zip2john"},
        {{"rar"}, "RAR", "rar2john"},
        {{"7z"}, "7-Zip", "7z2john"},
    };
    for (const auto &[suffixes, label, tool] : kinds)
        if (suffixes.contains(suffix)) {
            *name = label;
            return tool;
        }
    return {};
}

// A script found as .py or .pl is run through its interpreter.
QStringList invoke(const QString &extractor, const QString &file) {
    if (extractor.endsWith(".py"))
        return {"python3", extractor, file};
    if (extractor.endsWith(".pl"))
        return {"perl", extractor, file};
    return {extractor, file};
}

QString runToFile(const QStringList &command, const QString &outPath, const std::atomic_bool &cancelled) {
    QProcess process;
    process.setStandardOutputFile(outPath);
    process.start(command.first(), command.mid(1));
    if (!process.waitForStarted())
        return QStringLiteral("%1 could not be started").arg(command.first());
    while (process.state() != QProcess::NotRunning) {
        if (cancelled) {
            process.kill();
            process.waitForFinished();
            return QStringLiteral("cancelled");
        }
        process.waitForFinished(200);
    }
    return process.exitCode() == 0 && QFileInfo(outPath).size() > 0 ? QString()
             : QStringLiteral("The file's password hash could not be read; it may not be protected, or the format is unsupported");
}

} // namespace

PasswordTools::Kind PasswordTools::identify(const QString &file) {
    QString name;
    const QString tool = extractorFor(QFileInfo(file).suffix().toLower(), &name);
    if (tool.isEmpty())
        return {QFileInfo(file).suffix().toUpper(), {}, false};
    const QString extractor = find(tool);
    return {name, extractor, !extractor.isEmpty()};
}

bool PasswordTools::available() {
    if (find("john").isEmpty())
        return false;
    for (const char *tool : {"pdf2john", "office2john", "zip2john"})
        if (!find(tool).isEmpty())
            return true;
    return false;
}

QString PasswordTools::parseCracked(const QString &johnOutput) {
    // john prints the password, then the source in parentheses:
    // "segredo123      (?)"  or  "segredo123  (file.pdf)"
    static const QRegularExpression line(R"(^(.*\S)\s+\([^)]*\)\s*$)", QRegularExpression::MultilineOption);
    const auto match = line.match(johnOutput);
    return match.hasMatch() ? match.captured(1) : QString();
}

PasswordTools::Outcome PasswordTools::recover(const QString &file, const QStringList &hintWords, const QString &workDir,
                                              const std::atomic_bool &cancelled, const Progress &progress) {
    Outcome outcome;
    const Kind kind = identify(file);
    if (!kind.supported) {
        outcome.error = QStringLiteral("This kind of file is not supported");
        return outcome;
    }
    const QString john = find("john");
    if (john.isEmpty()) {
        outcome.error = QStringLiteral("John the Ripper is not installed");
        return outcome;
    }
    QDir().mkpath(workDir);
    const QString hashPath = workDir + "/hash.txt";
    if (const QString problem = runToFile(invoke(kind.extractor, file), hashPath, cancelled); !problem.isEmpty()) {
        outcome.error = problem == "cancelled" ? QString() : problem;
        outcome.ok = problem == "cancelled";
        return outcome;
    }

    // The dictionary: the user's own hints first (most likely), then the
    // built-in common list, then a system wordlist if the machine has one.
    const QString dictPath = workDir + "/dictionary.txt";
    QFile dict(dictPath);
    if (!dict.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        outcome.error = QStringLiteral("A working folder could not be written");
        return outcome;
    }
    QStringList seen;
    auto add = [&](const QString &word) {
        const QString trimmed = word.trimmed();
        if (!trimmed.isEmpty() && !seen.contains(trimmed)) {
            seen << trimmed;
            dict.write(trimmed.toUtf8() + "\n");
        }
    };
    for (const QString &hint : hintWords)
        add(hint);
    QFile builtin(":/assets/common-passwords.txt");
    if (builtin.open(QIODevice::ReadOnly))
        for (const QByteArray &word : builtin.readAll().split('\n'))
            add(QString::fromUtf8(word));
    dict.close();
    qint64 total = seen.size();
    for (const char *system : {"/usr/share/wordlists/rockyou.txt", "/usr/share/dict/words"})
        if (QFileInfo::exists(system)) {
            total = 0;  // a big list: a count would be misleading, so show none
            break;
        }

    // Run john: the small dictionary with rules first (fast, mangles the
    // user's hints into their common variations), then the big list if present.
    const QString potPath = workDir + "/run.pot";
    const QString session = workDir + "/session";
    QFile::remove(potPath);
    QStringList passes{dictPath};
    for (const char *system : {"/usr/share/wordlists/rockyou.txt"})
        if (QFileInfo::exists(system))
            passes << system;

    QElapsedTimer clock;
    clock.start();
    qint64 tried = 0;
    for (const QString &wordlist : passes) {
        if (cancelled)
            break;
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        QStringList args{"--wordlist=" + wordlist, "--rules", "--pot=" + potPath,
                         "--session=" + session + QString::number(passes.indexOf(wordlist)), hashPath};
        process.start(john, args);
        if (!process.waitForStarted()) {
            outcome.error = QStringLiteral("John the Ripper could not be started");
            return outcome;
        }
        QString text;
        static const QRegularExpression rate(R"((\d+)g\s)");
        while (process.state() != QProcess::NotRunning) {
            if (cancelled) {
                process.kill();
                process.waitForFinished();
                outcome.ok = true;
                break;
            }
            process.waitForReadyRead(400);
            text += QString::fromLatin1(process.readAll());
            // Count candidates roughly by elapsed time against the dictionary;
            // exact counts need john's status line, which it prints on demand.
            if (total > 0) {
                tried = qMin<qint64>(total, qint64(clock.elapsed() / 1000.0 * 400));
                progress(tried, total);
            } else {
                progress(clock.elapsed() / 1000, 0);
            }
        }
        text += QString::fromLatin1(process.readAll());
        if (!cancelled)
            outcome.ok = true;
    }

    // Whatever was cracked sits in the pot file; ask john to show it.
    QProcess show;
    show.start(john, {"--show", "--pot=" + potPath, hashPath});
    show.waitForFinished(10000);
    const QString shown = QString::fromUtf8(show.readAllStandardOutput());
    const QString password = parseCracked(shown);
    if (!password.isEmpty()) {
        outcome.found = true;
        outcome.password = password;
        outcome.ok = true;
    }
    outcome.tried = tried;
    // The hint words and the recovered password are the user's secrets; the
    // working files holding them are removed as soon as we're done.
    QFile::remove(hashPath);
    QFile::remove(dictPath);
    QFile::remove(potPath);
    QDir(workDir).removeRecursively();
    return outcome;
}

namespace {

// The modern Office container is a zip of XML; its editing protections are
// plain tags we can take out. (The macro forms end in m.)
bool isOoxml(const QString &file) {
    static const QStringList ok{"xlsx", "xlsm", "xltx", "xltm", "docx", "docm",
                                "dotx", "dotm", "pptx", "pptm", "potx", "potm"};
    return ok.contains(QFileInfo(file).suffix().toLower());
}

QStringList zipEntries(const QString &file) {
    QProcess p;
    p.start("unzip", {"-Z1", file});
    p.waitForFinished(15000);
    return QString::fromUtf8(p.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
}

QByteArray zipEntry(const QString &file, const QString &entry) {
    QProcess p;
    p.start("unzip", {"-p", file, entry});
    p.waitForFinished(15000);
    return p.readAllStandardOutput();
}

} // namespace

PasswordTools::Protection PasswordTools::detectProtection(const QString &file) {
    Protection protection;
    if (!isOoxml(file)) {
        protection.note = QObject::tr("Only modern Office files (.xlsx, .docx, .pptx and their macro forms) are handled here.");
        return protection;
    }
    const QStringList entries = zipEntries(file);
    bool sheet = false, vba = false, vbaLocked = false;
    for (const QString &entry : entries) {
        if (entry.startsWith("xl/worksheets/") && entry.endsWith(".xml")
            && zipEntry(file, entry).contains("<sheetProtection"))
            sheet = true;
        if (entry.endsWith("vbaProject.bin")) {
            vba = true;
            if (zipEntry(file, entry).contains("DPB="))
                vbaLocked = true;
        }
    }
    if (sheet)
        protection.what << QObject::tr("Excel sheet");
    const QByteArray workbook = zipEntry(file, "xl/workbook.xml");
    if (workbook.contains("<workbookProtection") || workbook.contains("<fileSharing"))
        protection.what << QObject::tr("Excel workbook");
    const QByteArray settings = zipEntry(file, "word/settings.xml");
    if (settings.contains("<w:documentProtection") || settings.contains("<w:writeProtection"))
        protection.what << QObject::tr("Word editing lock");
    if (zipEntry(file, "ppt/presentation.xml").contains("<p:modifyVerifier"))
        protection.what << QObject::tr("PowerPoint change lock");
    if (vbaLocked)
        protection.what << QObject::tr("VBA project");
    protection.removable = !protection.what.isEmpty();
    if (!protection.removable)
        protection.note = vba ? QObject::tr("No editing protection found (the VBA project is not locked).")
                              : QObject::tr("No editing protection found. If the file asks for a password to open, use the recovery above instead.");
    return protection;
}

bool PasswordTools::canUnlock() {
    return !QStandardPaths::findExecutable("unzip").isEmpty()
        && !QStandardPaths::findExecutable("zip").isEmpty();
}

PasswordTools::Outcome PasswordTools::unlock(const QString &file, const QString &outPath,
                                             const std::atomic_bool &cancelled, const Progress &progress) {
    Outcome outcome;
    if (!isOoxml(file)) {
        outcome.error = QObject::tr("Only modern Office files (.xlsx, .docx, .pptx and their macro forms) are handled here.");
        return outcome;
    }
    if (!canUnlock()) {
        outcome.error = QObject::tr("This needs the zip and unzip tools.");
        return outcome;
    }
    QTemporaryDir temp;
    if (!temp.isValid()) {
        outcome.error = QObject::tr("Could not create a working folder");
        return outcome;
    }
    const QString dir = temp.path();
    QProcess unzip;
    unzip.start("unzip", {"-oq", file, "-d", dir});
    unzip.waitForFinished(60000);
    if (unzip.exitCode() != 0) {
        outcome.error = QObject::tr("Could not open the file");
        return outcome;
    }
    if (cancelled.load())
        return outcome;
    if (progress)
        progress(1, 3);

    // Strip each protection tag. They are self-closed tags, so a non-greedy
    // match up to the next '>' removes exactly one.
    static const QList<std::pair<QString, QString>> edits{
        {"<sheetProtection", ""},   {"<workbookProtection", ""},
        {"<fileSharing", ""},       {"<w:documentProtection", ""},
        {"<w:writeProtection", ""}, {"<p:modifyVerifier", ""}};
    bool changed = false;
    QDirIterator it(dir, QStringList{"*.xml"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        QString text = QString::fromUtf8(f.readAll());
        f.close();
        const QString before = text;
        for (const auto &edit : edits) {
            const QRegularExpression re(QRegularExpression::escape(edit.first) + "\\b[^>]*/?>");
            text.remove(re);
        }
        if (text != before) {
            QFile w(path);
            if (w.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                w.write(text.toUtf8());
                changed = true;
            }
        }
    }

    // The VBA project password: neutralising the DPB key makes Office drop
    // the lock on next open. Same length, so the binary stays valid.
    QDirIterator vit(dir, QStringList{"vbaProject.bin"}, QDir::Files, QDirIterator::Subdirectories);
    while (vit.hasNext()) {
        const QString path = vit.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        QByteArray bin = f.readAll();
        f.close();
        if (bin.contains("DPB=")) {
            bin.replace("DPB=", "DPx=");
            QFile w(path);
            if (w.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                w.write(bin);
                changed = true;
            }
        }
    }
    if (progress)
        progress(2, 3);
    if (cancelled.load())
        return outcome;
    if (!changed) {
        outcome.error = QObject::tr("No editing protection was found to remove.");
        return outcome;
    }

    // Repack. [Content_Types].xml and every part go back in; a plain zip is a
    // valid OOXML container.
    QFile::remove(outPath);
    QProcess zip;
    zip.setWorkingDirectory(dir);
    zip.start("zip", {"-r", "-X", "-q", outPath, "."});
    zip.waitForFinished(120000);
    if (zip.exitCode() != 0 || !QFileInfo::exists(outPath)) {
        outcome.error = QObject::tr("Could not save the unlocked copy");
        return outcome;
    }
    if (progress)
        progress(3, 3);
    outcome.ok = true;
    outcome.found = true;
    return outcome;
}
