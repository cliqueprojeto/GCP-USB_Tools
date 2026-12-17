#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>

// Open and save dialogs, behind an interface so tests can answer them.
// `purpose` comes back with the answer, so one picker serves every button.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    struct Request {
        QString purpose;
        QString title;
        QString filterName;      // empty: no filter
        QStringList patterns;    // e.g. {"*.iso", "*.img"}
        bool directory = false;  // choose a folder
        bool save = false;       // a save dialog, with suggestedName
        QString suggestedName;
        QString startFolder;
    };
    virtual void pick(const Request &request) = 0;

signals:
    void picked(const QString &purpose, const QUrl &url);
    void failed(const QString &message);
};
